/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

extern "C" {
#include <pd-lua/luas/lua/lua.h>

#define PLUGDATA 1
#include <pd-lua/pdlua.h>
#undef PLUGDATA
}

#include "GraphicsObject.h"

// Turns the properties a Lua object declares in its properties() method into regular object parameters,
// and sends inspector changes back to the Lua method that belongs to each property
class LuaProperties {
    struct Property {
        std::unique_ptr<Value> value;
        ParameterType type;
        String method;
    };

    ObjectBase* object;
    Value::Listener* listener;
    void* target = nullptr;
    ObjectParameters* parameters = nullptr;

    // Values are reused across loads, so the inspector's pointers to them stay valid
    HeapArray<Property> properties;
    size_t numLoaded = 0;
    ParameterCategory currentCategory;
    int numFrames = 0;

    // The properties that are currently running their object's Lua properties method, only set during load()
    static inline LuaProperties* active = nullptr;

public:
    LuaProperties(ObjectBase* object, Value::Listener* listener)
        : object(object)
        , listener(listener)
    {
    }

    // Runs the object's Lua properties method, which adds its properties to params through propertiesCallback
    void load(t_pdlua* pdlua, ObjectParameters& params)
    {
        auto const propertiesFn = pdlua->pd.te_pd->c_propertiesfn;
        if (!propertiesFn)
            return;

        ScopedValueSetter<LuaProperties*> const activeSetter(active, this);
        pdlua->properties.plugdata_properties_callback = &propertiesCallback;
        target = pdlua;
        numLoaded = 0;
        numFrames = 0;
        parameters = &params;
        currentCategory = cGeneral;
        propertiesFn(&pdlua->pd.te_g, nullptr);
        parameters = nullptr;
    }

    void propertyChanged(Value& v)
    {
        for (size_t i = 0; i < numLoaded; i++) {
            auto const& [value, type, method] = properties[i];
            if (!value->refersToSameSourceAs(v))
                continue;

            auto* instance = object->pd;
            auto* methodSym = instance->generateSymbol(method);
            if (type == tColour) {
                auto* hex = instance->generateSymbol("#" + getValue<Colour>(v).toString().substring(2));
                object->sendMessage("dialog", { instance->generateSymbol("colorpicker"), methodSym, hex });
            } else if (type == tString) {
                object->sendMessage("dialog", { instance->generateSymbol("text"), methodSym, instance->generateSymbol(v.toString()) });
            } else // combo/number/check are all just float
            {
                object->sendMessage("dialog", { instance->generateSymbol("number"), methodSym, getValue<float>(v) });
            }
            return;
        }
    }

private:
    Value* nextValue(ParameterType const type, String const& method, var const& init)
    {
        if (numLoaded == properties.size()) {
            properties.emplace_back(Property { std::make_unique<Value>(SynchronousValue()) });
            properties[numLoaded].value->addListener(listener);
        }

        auto& [value, propertyType, propertyMethod] = properties[numLoaded++];
        propertyType = type;
        propertyMethod = method;
        setValueExcludingListener(*value, init, listener);
        return value.get();
    }

    static void propertiesCallback(void* pdlua, t_symbol* sym, int const argc, t_atom* argv)
    {
        auto* self = active;
        if (!self || self->target != pdlua)
            return;

        auto const symbol = hash(sym->s_name);
        auto const atoms = pd::Atom::fromAtoms(argc, argv);
        auto& category = self->currentCategory;

        if (symbol == hash("add_frame_property") && atoms.size() >= 1) {
            auto const name = atoms[0].toString();
            category = name == cDimensions.name ? cDimensions : ParameterCategory { .name = name, .order = cGeneral.order + ++self->numFrames };
            return;
        }
        if (atoms.size() < 3)
            return;

        auto& parameters = *self->parameters;
        auto const label = atoms[0].toString();
        auto const method = atoms[1].toString();
        // Lua's default range is +-1e36, which doesn't fit in an int
        auto const toInt = [](float const f) { return std::isnan(f) ? 0 : static_cast<int>(jlimit<double>(std::numeric_limits<int>::min(), std::numeric_limits<int>::max(), f)); };

        if (symbol == hash("add_check_property")) {
            auto const init = var(atoms[2].getFloat() != 0.0f);
            parameters.addParamBool(label, category, self->nextValue(tBool, method, init), { "No", "Yes" }, init);
        } else if (symbol == hash("add_text_property")) {
            auto const init = var(atoms[2].toString());
            parameters.addParamString(label, category, self->nextValue(tString, method, init), init);
        } else if (symbol == hash("add_color_property")) {
            // A string default is a literal colour, instead of a theme colour ID
            auto const init = Colour::fromString("ff" + atoms[2].toString().fromFirstOccurrenceOf("#", false, false));
            parameters.addParamColour(label, category, self->nextValue(tColour, method, colourToVar(init)), init.toString());
        } else if (symbol == hash("add_int_property") && atoms.size() >= 5) {
            auto const init = var(toInt(atoms[2].getFloat()));
            parameters.addParamInt(label, category, self->nextValue(tInt, method, init), init, true, toInt(atoms[3].getFloat()), toInt(atoms[4].getFloat()));
        } else if (symbol == hash("add_float_property") && atoms.size() >= 5) {
            auto const init = var(atoms[2].getFloat());
            parameters.addParamFloat(label, category, self->nextValue(tFloat, method, init), init, true, atoms[3].getFloat(), atoms[4].getFloat());
        } else if (symbol == hash("add_combo_property") && atoms.size() >= 4) {
            StringArray options;
            for (int i = 3; i < atoms.size(); i++) {
                options.add(atoms[i].toString());
            }
            auto const init = var(toInt(atoms[2].getFloat()));
            parameters.addParamCombo(label, category, self->nextValue(tCombo, method, init), options, init);
        }
    }
};

// Opens the script of a Lua object in a text editor, and reloads it
class LuaScriptEditor {
    ObjectBase* object;
    std::unique_ptr<Component> textEditor;
    std::unique_ptr<Dialog> saveDialog;

public:
    explicit LuaScriptEditor(ObjectBase* object)
        : object(object)
    {
    }

    void addMenuOptions(PopupMenu& menu)
    {
        menu.addItem("Open lua editor", [_object = Component::SafePointer(object)] {
            if (!_object)
                return;
            _object->sendMessage("menu-open");
        });
        menu.addItem("Reload lua object", [this, _object = Component::SafePointer(object)] {
            if (!_object)
                return;
            recreateObject();
        });
    }

    void open(File const& script)
    {
        if (script.getFileName() == "pd.lua")
            return;

        if (textEditor) {
            textEditor->toFront(true);
            return;
        }

        auto* editor = object->cnv->editor;
        if (editor->openTextEditors.contains(object->ptr))
            return;

        auto onClose = [this, _object = Component::SafePointer(object), script](String const& newText, bool const hasChanged) {
            if (!_object)
                return;

            if (!hasChanged) {
                close();
                return;
            }

            Dialogs::showAskToSaveDialog(
                &saveDialog, textEditor.get(), "", [this, _object, script, newText](int const result) {
                    if (!_object || result == 0)
                        return;
                    if (result == 2) {
                        script.replaceWithText(newText);
                        recreateObject();
                    }
                    close();
                },
                15, false);
        };

        auto onSave = [this, _object = Component::SafePointer(object), script](String const& newText) {
            if (!_object)
                return;

            script.replaceWithText(newText);
            if (auto obj = object->ptr.get<void>()) {
                reloadScripts();
                GraphicsObject::graphics.repaint(obj.get(), 0);
            }
        };

        auto const scaleFactor = Component::getApproximateScaleFactorForComponent(editor);
        textEditor.reset(Dialogs::showTextEditorDialog(script.loadFileAsString(), "lua: " + object->getText().toString(), onClose, onSave, scaleFactor, true, script));

        if (textEditor)
            editor->openTextEditors.add_unique(object->ptr);
    }

private:
    void close()
    {
        object->cnv->editor->openTextEditors.remove_all(object->ptr);
        textEditor.reset(nullptr);
    }

    // Call this with the Pd lock held
    void reloadScripts()
    {
        libpd_set_instance(&pd_maininstance);
        t_symbol* const receivers[] = { gensym("pdluax"), gensym("pdluaxjit") };
        object->pd->setThis();

        for (auto const* receiver : receivers) {
            if (receiver->s_thing)
                pd_typedmess(receiver->s_thing, gensym("reload"), 0, nullptr);
        }
    }

    void recreateObject()
    {
        // prevent potential crash if this was selected
        if (auto* s = object->cnv->editor->getSidebarForPanel(Sidebar::InspectorPanel))
            s->hideParameters();

        if (auto obj = object->ptr.get<t_gobj>()) {
            reloadScripts();
            if (auto patch = object->cnv->patch.getPointer())
                pd::Interface::recreateTextObject(patch.get(), obj.get());
        }
        object->cnv->synchronise();
    }
};

class LuaGUIObject final : public GraphicsObject {
    LuaProperties properties;
    LuaScriptEditor scriptEditor;

public:
    LuaGUIObject(pd::WeakReference const& ptr, Object* parent)
        : GraphicsObject(ptr, parent)
        , properties(this, &propertyListener)
        , scriptEditor(this)
    {
    }

    void getMenuOptions(PopupMenu& menu) override
    {
        scriptEditor.addMenuOptions(menu);
    }

    ObjectParameters getParameters() override
    {
        auto parameters = ObjectBase::getParameters();
        if (auto pdlua = ptr.get<t_pdlua>())
            properties.load(pdlua.get(), parameters); // callback adds to this instead of object->objectParameters
        return parameters;
    }

    void propertyChanged(Value& v) override
    {
        properties.propertyChanged(v);
    }

    void receiveObjectMessage(hash32 const symbol, SmallArray<pd::Atom> const& atoms) override
    {
        if (symbol == hash("open_textfile") && atoms.size() >= 1)
            scriptEditor.open(File(atoms[0].toString()));
    }
};

// A non-GUI Lua object, that we would still like to have clickable for opening the editor
class LuaTextObject final : public TextObjectBase {
    LuaProperties properties;
    LuaScriptEditor scriptEditor;

public:
    LuaTextObject(pd::WeakReference const& ptr, Object* parent)
        : TextObjectBase(ptr, parent)
        , properties(this, &propertyListener)
        , scriptEditor(this)
    {
    }

    void selectionChanged(bool const selected) override
    {
        pd->enqueueFunctionAsync<t_pd>(ptr, [selected](t_pd* object) {
            GraphicsObject::sendEvent(object, { .type = selected ? PLUGDATA_SELECT : PLUGDATA_DESELECT });
        });
    }

    ObjectParameters getParameters() override
    {
        auto parameters = ObjectBase::getParameters();
        if (auto pdlua = ptr.get<t_pdlua>())
            properties.load(pdlua.get(), parameters); // callback adds to this instead of object->objectParameters
        return parameters;
    }

    void propertyChanged(Value& v) override
    {
        TextObjectBase::propertyChanged(v);
        properties.propertyChanged(v);
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (e.mods.isLeftButtonDown() && getValue<bool>(object->locked) && hasScript())
            sendMessage("menu-open");
    }

    void receiveObjectMessage(hash32 const symbol, SmallArray<pd::Atom> const& atoms) override
    {
        if (symbol == hash("open_textfile") && atoms.size() >= 1)
            scriptEditor.open(File(atoms[0].toString()));
    }

    void getMenuOptions(PopupMenu& menu) override
    {
        if (hasScript())
            scriptEditor.addMenuOptions(menu);
    }

private:
    bool hasScript()
    {
        auto const text = getText();
        return text != "pdlua" && text != "pdluax";
    }
};
