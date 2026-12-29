/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

extern "C" {
#include <pd-lua/luas/lua/lua.h>

#define NANOSVG_IMPLEMENTATION
#include <pd-lua/svg/nanosvg.h>

#define PLUGDATA 1
#include <pd-lua/pdlua.h>
#undef PLUGDATA
}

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

class LuaObject final : public ObjectBase
    , private Value::Listener, private AsyncUpdater {
    Colour currentColour;

    t_symbol* pdluaxSymbol;
    t_symbol* pdluaxjitSymbol;

    bool isSelected = false;
    Value zoomScale;
    std::unique_ptr<Component> textEditor;
    std::unique_ptr<Dialog> saveDialog;

    LuaProperties properties;

    int currentTouchIndex = -1;

    UnorderedSegmentedMap<hash32, VZTexture::Ptr> images;

    struct LuaGuiMessage {
        t_symbol* symbol;
        SmallArray<t_atom> data;
        int size;

        LuaGuiMessage() { }

        LuaGuiMessage(t_symbol* sym, int const argc, t_atom* argv)
            : symbol(sym)
        {
            data = SmallArray<t_atom>(argv, argv + argc);
            size = argc;
        }

        LuaGuiMessage(LuaGuiMessage const& other) noexcept
        {
            symbol = other.symbol;
            size = other.size;
            data = other.data;
        }

        LuaGuiMessage& operator=(LuaGuiMessage const& other) noexcept
        {
            // Check for self-assignment
            if (this != &other) {
                symbol = other.symbol;
                size = other.size;
                data = other.data;
            }

            return *this;
        }
    };

    CriticalSection frameSwapLock;
    UnorderedSegmentedMap<int, HeapArray<LuaGuiMessage>> guiCommandBuffer;
    UnorderedSegmentedMap<int, HeapArray<LuaGuiMessage>> currentFrame;

    static inline auto allDrawTargets = UnorderedMap<t_pdlua*, SmallArray<LuaObject*>>();

public:
    LuaObject(pd::WeakReference const& ptr, Object* parent)
        : ObjectBase(ptr, parent)
        , properties(this, &propertyListener)
    {
        if (auto pdlua = ptr.get<t_pdlua>()) {
            pdlua->gfx.plugdata_draw_callback = &drawCallback;
            allDrawTargets[pdlua.get()].add(this);

            libpd_set_instance(&pd_maininstance);
            pdluaxSymbol = gensym("pdluax");
            pdluaxjitSymbol = gensym("pdluaxjit");
            pd->setThis();
        }

        parentHierarchyChanged();
    }

    ~LuaObject() override
    {
        pd->lockAudioThread();
        auto& listeners = allDrawTargets[ptr.getRawUnchecked<t_pdlua>()];
        listeners.erase(std::ranges::remove(listeners, this).begin(), listeners.end());
        pd->unlockAudioThread();

        zoomScale.removeListener(this);
    }

    // We can only attach the zoomscale to canvas after the canvas has been added to its own parent
    // When initialising, this isn't always the case
    void parentHierarchyChanged() override
    {
        // We need to get the actual zoom from the top level canvas, not of the graph this happens to be inside of
        auto const* topLevelCanvas = cnv;
        while (auto const* nextCanvas = topLevelCanvas->findParentComponentOfClass<Canvas>()) {
            topLevelCanvas = nextCanvas;
        }

        zoomScale.referTo(topLevelCanvas->zoomScale);
        zoomScale.addListener(this);
        sendRepaintMessage();
    }

    Rectangle<int> getPdBounds() override
    {
        if (auto gobj = ptr.get<t_pdlua>()) {
            auto* patch = cnv->patch.getRawPointer();

            int x = 0, y = 0, w = 0, h = 0;
            pd::Interface::getObjectBounds(patch, gobj.cast<t_gobj>(), &x, &y, &w, &h);

            return Rectangle<int>(x, y, gobj->gfx.width + 1, gobj->gfx.height + 1);
        }

        return { };
    }

    void setPdBounds(Rectangle<int> const b) override
    {
        if (auto gobj = ptr.get<t_pdlua>()) {
            auto* patch = object->cnv->patch.getRawPointer();

            pd::Interface::moveObject(patch, gobj.cast<t_gobj>(), b.getX(), b.getY());
            gobj->gfx.width = b.getWidth() - 1;
            gobj->gfx.height = b.getHeight() - 1;
        }

        sendRepaintMessage();
    }

    void updateSizeProperty() override
    {
    }

    void getMenuOptions(PopupMenu& menu) override
    {
        menu.addItem("Open lua editor", [_this = SafePointer(this)] {
            if (!_this)
                return;
            _this->sendMessage("menu-open");
        });
        menu.addItem("Reload lua object", [_this = SafePointer(this)] {
            if (!_this)
                return;

            // prevent potential crash if this was selected
            if (auto* s = _this->cnv->editor->getSidebarForPanel(Sidebar::InspectorPanel))
                s->hideParameters();

            if (auto pdlua = _this->ptr.get<t_pd>()) {
                // Reload the lua script
                if (_this->pdluaxSymbol->s_thing)
                    pd_typedmess(_this->pdluaxSymbol->s_thing, gensym("reload"), 0, nullptr);
                if (_this->pdluaxjitSymbol->s_thing)
                    pd_typedmess(_this->pdluaxjitSymbol->s_thing, gensym("reload"), 0, nullptr);

                // Recreate this object
                if (auto patch = _this->cnv->patch.getPointer()) {
                    pd::Interface::recreateTextObject(patch.get(), pdlua.cast<t_gobj>());
                }
                _this->cnv->synchronise();
            }
        });
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (currentTouchIndex > 0)
            return; // already has a touch
        currentTouchIndex = e.source.getIndex();

        pd->enqueueFunctionAsync<t_pdlua>(ptr, [x = e.x, y = e.y](t_pdlua* pdlua) {
            pdlua->gfx.pdlua_gfx_mouse_down(pdlua, x, y);
        });
    }

    void mouseDrag(MouseEvent const& e) override
    {
        if (e.source.getIndex() != currentTouchIndex)
            return;

        pd->enqueueFunctionAsync<t_pdlua>(ptr, [x = e.x, y = e.y](t_pdlua* pdlua) {
            pdlua->gfx.pdlua_gfx_mouse_drag(pdlua, x, y);
        });
    }

    void mouseMove(MouseEvent const& e) override
    {
        pd->enqueueFunctionAsync<t_pdlua>(ptr, [x = e.x, y = e.y](t_pdlua* pdlua) {
            pdlua->gfx.pdlua_gfx_mouse_move(pdlua, x, y);
        });
    }

    void mouseUp(MouseEvent const& e) override
    {
        currentTouchIndex = -1;

        pd->enqueueFunctionAsync<t_pdlua>(ptr, [x = e.x, y = e.y](t_pdlua* pdlua) {
            pdlua->gfx.pdlua_gfx_mouse_up(pdlua, x, y);
        });
    }

    void mouseEnter(MouseEvent const& e) override
    {
        pd->enqueueFunctionAsync<t_pdlua>(ptr, [x = e.x, y = e.y](t_pdlua* pdlua) {
            pdlua->gfx.pdlua_gfx_mouse_enter(pdlua, x, y);
        });
    }

    void mouseExit(MouseEvent const& e) override
    {
        pd->enqueueFunctionAsync<t_pdlua>(ptr, [x = e.x, y = e.y](t_pdlua* pdlua) {
            pdlua->gfx.pdlua_gfx_mouse_exit(pdlua, x, y);
        });
    }

    void selectionChanged(bool const selected) override
    {
        pd->enqueueFunctionAsync<t_pdlua>(ptr, [selected](t_pdlua* pdlua) {
            pdlua->gfx.pdlua_gfx_select(pdlua, selected);
        });
    }

    void sendRepaintMessage()
    {
        pd->enqueueFunctionAsync<t_pdlua>(ptr, [](t_pdlua* pdlua) {
            pdlua->gfx.pdlua_gfx_repaint(pdlua, 0);
        });
    }

    void resized() override
    {
        sendRepaintMessage();
    }

    void lookAndFeelChanged() override
    {
        sendRepaintMessage();
    }

    void handleAsyncUpdate() override
    {
        repaint();
    }

    void render(VZGraphics& g) override
    {
        VZGraphics::ScopedSaveState const state(g);

        frameSwapLock.enter();
        auto frames = currentFrame;
        frameSwapLock.exit();

        g.reduceClipRegion(getLocalBounds().toFloat(), getPlugDataLook(*this).getObjectCornerRadius());

        for (auto& [layer, layerMessages] : frames) {
            VZGraphics::ScopedSaveState const layerState(g);
            for (auto& guiMessage : layerMessages) {
                handleGuiMessage(g, guiMessage.symbol, guiMessage.size, guiMessage.data.data());
            }
        }
    }

    void valueChanged(Value& v) override
    {
        sendRepaintMessage();
    }

    static void drawSVG(VZGraphics& g, char const* svgText)
    {
        std::string svgCopy(svgText);
        auto* svg = nsvgParse(svgCopy.data(), "px", 96);
        if (!svg)
            return;

        auto const setFill = [&g](NSVGpaint const& paint, float const opacity) {
            auto const getColour = [opacity](uint32_t const colour) {
                return Colour(static_cast<uint8>(colour), static_cast<uint8>(colour >> 8), static_cast<uint8>(colour >> 16), static_cast<uint8>(colour >> 24)).withMultipliedAlpha(opacity);
            };

            if (paint.type == NSVG_PAINT_COLOR) {
                g.setColour(getColour(paint.color));
                return;
            }

            auto const& gradient = *paint.gradient;
            auto const* t = gradient.xform;
            auto const inverse = AffineTransform(t[0], t[2], t[4], t[1], t[3], t[5]).inverted();
            auto const start = Point<float>().transformedBy(inverse);
            bool const isRadial = paint.type == NSVG_PAINT_RADIAL_GRADIENT;
            auto const end = isRadial ? start.translated(160.0f, 0.0f) : Point<float>(0.0f, 1.0f).transformedBy(inverse);
            g.setGradientFill(ColourGradient(getColour(gradient.stops[0].color), start, getColour(gradient.stops[gradient.nstops - 1].color), end, isRadial));
        };

        for (auto const* shape = svg->shapes; shape; shape = shape->next) {
            if (!(shape->flags & NSVG_FLAGS_VISIBLE))
                continue;

            Path path;
            for (auto const* subPath = shape->paths; subPath; subPath = subPath->next) {
                path.startNewSubPath(subPath->pts[0], subPath->pts[1]);
                for (int i = 1; i < subPath->npts; i += 3) {
                    auto const* p = &subPath->pts[2 * i];
                    path.cubicTo(p[0], p[1], p[2], p[3], p[4], p[5]);
                }
                if (subPath->closed)
                    path.closeSubPath();
            }

            if (shape->fill.type) {
                setFill(shape->fill, shape->opacity);
                g.fillPath(path);
            }

            if (shape->stroke.type) {
                auto const joint = shape->strokeLineJoin == NSVG_JOIN_ROUND ? PathStrokeType::curved : shape->strokeLineJoin == NSVG_JOIN_BEVEL ? PathStrokeType::beveled : PathStrokeType::mitered;
                auto const cap = shape->strokeLineCap == NSVG_CAP_ROUND ? PathStrokeType::rounded : shape->strokeLineCap == NSVG_CAP_SQUARE ? PathStrokeType::square : PathStrokeType::butt;
                setFill(shape->stroke, shape->opacity);
                g.strokePath(path, PathStrokeType(shape->strokeWidth, joint, cap));
            }
        }

        nsvgDelete(svg);
    }

    static Path createPath(int const argc, t_atom const* argv)
    {
        Path path;
        for (int i = 0; i + 1 < argc; i += 2) {
            auto const point = Point<float>(atom_getfloat(argv + i), atom_getfloat(argv + i + 1));
            i ? path.lineTo(point) : path.startNewSubPath(point);
        }
        return path;
    }

    void handleGuiMessage(VZGraphics& g, t_symbol* sym, int const argc, t_atom* argv)
    {
        auto const& colours = getThemeColours();

        switch (hash(sym->s_name)) {
        case hash("lua_set_color"): {
            // NaN becomes 0
            auto const clamped = [argv](int const i, float const max) { auto const f = atom_getfloat(argv + i); return f > 0.0f ? std::min(f, max) : 0.0f; };
            if (argc >= 3) {
                Colour const color(static_cast<uint8>(clamped(0, 255.0f)),
                    static_cast<uint8>(clamped(1, 255.0f)),
                    static_cast<uint8>(clamped(2, 255.0f)));

                currentColour = color.withAlpha(argc >= 4 ? clamped(3, 1.0f) : 1.0f);
                g.setColour(currentColour);
            }
            break;
        }
        case hash("lua_stroke_line"): {
            if (argc >= 4) {
                float const x1 = atom_getfloat(argv);
                float const y1 = atom_getfloat(argv + 1);
                float const x2 = atom_getfloat(argv + 2);
                float const y2 = atom_getfloat(argv + 3);
                float const lineThickness = argc >= 5 ? atom_getfloat(argv + 4) : 1.0f;

                g.drawLine(x1, y1, x2, y2, lineThickness);
            }
            break;
        }
        case hash("lua_fill_ellipse"): {
            if (argc >= 4) {
                float const x = atom_getfloat(argv);
                float const y = atom_getfloat(argv + 1);
                float const w = atom_getfloat(argv + 2);
                float const h = atom_getfloat(argv + 3);

                g.fillEllipse({ x, y, w, h });
            }
            break;
        }
        case hash("lua_stroke_ellipse"): {
            if (argc >= 4) {
                float const x = atom_getfloat(argv);
                float const y = atom_getfloat(argv + 1);
                float const w = atom_getfloat(argv + 2);
                float const h = atom_getfloat(argv + 3);
                float const lineThickness = argc >= 5 ? atom_getfloat(argv + 4) : 1.0f;

                g.drawEllipse({ x, y, w, h }, lineThickness);
            }
            break;
        }
        case hash("lua_fill_rect"): {
            if (argc >= 4) {
                float const x = atom_getfloat(argv);
                float const y = atom_getfloat(argv + 1);
                float const w = atom_getfloat(argv + 2);
                float const h = atom_getfloat(argv + 3);

                g.fillRect(Rectangle<float>(x, y, w, h));
            }
            break;
        }
        case hash("lua_stroke_rect"): {
            if (argc >= 5) {
                float const x = atom_getfloat(argv);
                float const y = atom_getfloat(argv + 1);
                float const w = atom_getfloat(argv + 2);
                float const h = atom_getfloat(argv + 3);
                float const lineThickness = atom_getfloat(argv + 4);

                // Rectangles are one device pixel thicker than the width that Lua asks for
                g.drawRect({ x, y, w, h }, lineThickness + 1.0f / g.getPhysicalPixelScaleFactor());
            }
            break;
        }
        case hash("lua_fill_rounded_rect"): {
            if (argc >= 5) {
                float const x = atom_getfloat(argv);
                float const y = atom_getfloat(argv + 1);
                float const w = atom_getfloat(argv + 2);
                float const h = atom_getfloat(argv + 3);
                float const cornerRadius = atom_getfloat(argv + 4);

                g.fillRoundedRectangle(Rectangle<float>(x, y, w, h), cornerRadius);
            }
            break;
        }

        case hash("lua_stroke_rounded_rect"): {
            if (argc >= 6) {
                float const x = atom_getfloat(argv);
                float const y = atom_getfloat(argv + 1);
                float const w = atom_getfloat(argv + 2);
                float const h = atom_getfloat(argv + 3);
                float const cornerRadius = atom_getfloat(argv + 4);
                float const lineThickness = atom_getfloat(argv + 5);

                g.drawRoundedRectangle({ x, y, w, h }, cornerRadius, lineThickness);
            }
            break;
        }
        case hash("lua_draw_line"): {
            if (argc >= 4) {
                float const x1 = atom_getfloat(argv);
                float const y1 = atom_getfloat(argv + 1);
                float const x2 = atom_getfloat(argv + 2);
                float const y2 = atom_getfloat(argv + 3);
                float const lineThickness = argc >= 5 ? atom_getfloat(argv + 4) : 1.0f;

                g.drawLine(x1, y1, x2, y2, lineThickness);
            }
            break;
        }
        case hash("lua_draw_text"): {
            if (argc >= 4) {
                float const x = atom_getfloat(argv + 1);
                float const y = atom_getfloat(argv + 2);
                float const w = atom_getfloat(argv + 3);
                // Same defaults as pdlua's draw_text
                float const fontHeight = argc >= 5 ? atom_getfloat(argv + 4) : 12.0f;
                float const align = argc >= 6 ? atom_getfloat(argv + 5) : 0.0f;
                int const alignment = align >= 0.0f && align < 9.0f ? static_cast<int>(align) : 0;
                auto const text = String::fromUTF8(atom_getsymbol(argv)->s_name);

                float ax = x, ay = y;

                AttributedString txt;
                txt.append(text, Fonts::getDefaultFont(fontHeight * 1.21f), currentColour);

                TextLayout layout;
                layout.createLayout(txt, w);
                auto textW = layout.getWidth();
                auto textH = layout.getHeight();

                switch (alignment) {
                case 1:
                case 4:
                case 7:
                    ax = x - textW / 2.0f;
                    break; // CENTER_X
                case 2:
                case 5:
                case 8:
                    ax = x - textW;
                    break; // RIGHT
                default:
                    break; // LEFT
                }

                switch (alignment) {
                case 3:
                case 4:
                case 5:
                    ay = y - textH / 2.0f;
                    break; // MIDDLE
                case 6:
                case 7:
                case 8:
                    ay = y - textH;
                    break; // BOTTOM
                default:
                    break; // TOP
                }

                g.drawTextLayout(layout, Rectangle<float>(ax, ay, w, textH), false);
            }
            break;
        }
        case hash("lua_fill_path"): {
            if (argc < 2)
                break;

            auto path = createPath(argc, argv);
            path.closeSubPath();
            g.fillPath(path);
            break;
        }
        case hash("lua_stroke_path"): {
            if (argc < 3)
                break;

            g.strokePath(createPath(argc - 1, argv + 1), PathStrokeType(atom_getfloat(argv)));
            break;
        }
        case hash("lua_fill_all"): {
            auto const bounds = getLocalBounds().toFloat();
            auto const outlineColour = isSelected ? colours.objectSelectedOutlineColour : colours.objectOutlineColour;

            g.fillRoundedRectangle(bounds, getPlugDataLook(*this).getObjectCornerRadius(), currentColour, outlineColour);

            // Make sure subsequent draw calls cannot render over the outline
            g.reduceClipRegion(bounds.reduced(0.75f), getPlugDataLook(*this).getObjectCornerRadius());
            break;
        }
        case hash("lua_draw_svg"): {
            if (argc >= 3) {
                VZGraphics::ScopedSaveState const state(g);
                g.addTransform(AffineTransform::translation(atom_getfloat(argv + 1), atom_getfloat(argv + 2)));
                drawSVG(g, atom_getsymbol(argv)->s_name);
            }
            break;
        }
        case hash("lua_draw_image"): {
            if (argc >= 3) {
                auto* path = atom_getsymbol(argv)->s_name;
                auto findFile = [this](String const& name) {
                    if (auto patch = cnv->patch.getPointer()) {
                        if ((name.startsWith("/") || name.startsWith("./") || name.startsWith("../")) && File(name).existsAsFile()) {
                            return File(name);
                        }

                        char dir[MAXPDSTRING];
                        char* file;

                        int const fd = canvas_open(patch.get(), name.toRawUTF8(), "", dir, &file, MAXPDSTRING, 0);
                        if (fd >= 0) {
                            sys_close(fd);
                            return File(String::fromUTF8(dir)).getChildFile(String::fromUTF8(file));
                        }
                    }
                    return File(name);
                };

                g.drawTexture(images[hash(path)], { atom_getfloat(argv + 1), atom_getfloat(argv + 2) }, [&] {
                    return ImageFileFormat::loadFrom(findFile(String::fromUTF8(path)));
                });
            }
            break;
        }
        case hash("lua_translate"): {
            if (argc >= 2) {
                float const tx = atom_getfloat(argv);
                float const ty = atom_getfloat(argv + 1);
                g.addTransform(AffineTransform::translation(tx, ty));
            }
            break;
        }
        case hash("lua_scale"): {
            if (argc >= 2) {
                float const sx = atom_getfloat(argv);
                float const sy = atom_getfloat(argv + 1);
                g.addTransform(AffineTransform::scale(sx, sy));
            }
            break;
        }
        case hash("lua_reset_transform"): {
            g.restoreState();
            g.saveState();
            break;
        }
        default:
            break;
        }
    }

    static void drawCallback(void* target, int const layer, t_symbol* sym, int argc, t_atom* argv)
    {
        for (auto* object : allDrawTargets[static_cast<t_pdlua*>(target)]) {
            if (sym == gensym("lua_resized")) {
                if (argc >= 2) {
                    if (auto pdlua = object->ptr.get<t_pdlua>()) {
                        pdlua->gfx.width = atom_getfloat(argv);
                        pdlua->gfx.height = atom_getfloat(argv + 1);
                    }

                    MessageManager::callAsync([_object = SafePointer(object->object)] {
                        if (_object)
                            _object->updateBounds();
                    });
                }
                return;
            }
            // Only keep complete frames: a paint that throws leaves a partial one
            auto& commands = object->guiCommandBuffer[layer];
            if (sym == gensym("lua_start_paint"))
                commands.clear();
            else if (commands.empty())
                continue;

            commands.add({ sym, argc, argv });
            if (sym == gensym("lua_end_paint")) {
                object->frameSwapLock.enter();
                object->currentFrame[layer] = commands;
                object->frameSwapLock.exit();
                commands.clear();
                object->triggerAsyncUpdate();
            }
        }
    }

    ObjectParameters getParameters() override
    {
        auto parameters = ObjectBase::getParameters();
        if (auto pdlua = ptr.get<t_pdlua>())
            properties.load(pdlua.get(), parameters); // callback adds to this instead of object->objectParameters
        return parameters;
    }

    void receiveObjectMessage(hash32 const symbol, SmallArray<pd::Atom> const& atoms) override
    {
        if (symbol == hash("open_textfile") && atoms.size() >= 1) {
            openTextEditor(File(atoms[0].toString()));
        }
    }

    void openTextEditor(File fileToOpen)
    {
        if (fileToOpen.getFileName() == "pd.lua") {
            return;
        }

        if (textEditor) {
            textEditor->toFront(true);
            return;
        }

        if (cnv->editor->openTextEditors.contains(ptr))
            return;

        auto onClose = [_this = SafePointer(this), this, fileToOpen](String const& newText, bool const hasChanged) {
            if (!_this)
                return;

            if (!hasChanged) {
                cnv->editor->openTextEditors.remove_all(ptr);
                textEditor.reset(nullptr);
                return;
            }

            Dialogs::showAskToSaveDialog(
                &saveDialog, textEditor.get(), "", [_this = SafePointer(this), newText, fileToOpen](int const result) mutable {
                    if (!_this)
                        return;
                    if (result == 2) {
                        fileToOpen.replaceWithText(newText);
                        if (auto pdlua = _this->ptr.get<t_pd>()) {
                            if (_this->pdluaxSymbol->s_thing)
                                pd_typedmess(_this->pdluaxSymbol->s_thing, gensym("reload"), 0, nullptr);
                            if (_this->pdluaxjitSymbol->s_thing)
                                pd_typedmess(_this->pdluaxjitSymbol->s_thing, gensym("reload"), 0, nullptr);
                            // Recreate this object
                            if (auto patch = _this->cnv->patch.getPointer()) {
                                pd::Interface::recreateTextObject(patch.get(), pdlua.cast<t_gobj>());
                            }
                        }
                        _this->cnv->editor->openTextEditors.remove_all(_this->ptr);
                        _this->textEditor.reset(nullptr);
                        _this->cnv->synchronise();
                    }
                    if (result == 1) {
                        _this->cnv->editor->openTextEditors.remove_all(_this->ptr);
                        _this->textEditor.reset(nullptr);
                    }
                },
                15, false);
        };

        auto onSave = [_this = SafePointer(this), this, fileToOpen](String const& newText) {
            if (!_this)
                return;

            fileToOpen.replaceWithText(newText);
            if (auto pdlua = ptr.get<t_pd>()) {
                if (pdluaxSymbol->s_thing)
                    pd_typedmess(pdluaxSymbol->s_thing, gensym("reload"), 0, nullptr);
                if (pdluaxjitSymbol->s_thing)
                    pd_typedmess(pdluaxjitSymbol->s_thing, gensym("reload"), 0, nullptr);
            }
            sendRepaintMessage();
        };

        auto const scaleFactor = getApproximateScaleFactorForComponent(cnv->editor);
        textEditor.reset(Dialogs::showTextEditorDialog(fileToOpen.loadFileAsString(), "lua: " + getText().toString(), onClose, onSave, scaleFactor, true, fileToOpen));

        if (textEditor)
            cnv->editor->openTextEditors.add_unique(ptr);
    }

    void propertyChanged(Value& v) override
    {
        properties.propertyChanged(v);
    }
};

// A non-GUI Lua object, that we would still like to have clickable for opening the editor
class LuaTextObject final : public TextObjectBase {
public:
    std::unique_ptr<Component> textEditor;
    std::unique_ptr<Dialog> saveDialog;
    t_symbol* pdluaxSymbol;
    t_symbol* pdluaxjitSymbol;
    LuaProperties properties;

    LuaTextObject(pd::WeakReference const& ptr, Object* object)
        : TextObjectBase(ptr, object)
        , properties(this, &propertyListener)
    {
        if (auto pdlua = ptr.get<t_pdlua>()) {
            libpd_set_instance(&pd_maininstance);
            pdluaxSymbol = gensym("pdluax");
            pdluaxjitSymbol = gensym("pdluaxjit");
            pd->setThis();
        }
    }

    void selectionChanged(bool const selected) override
    {
        pd->enqueueFunctionAsync<t_pdlua>(ptr, [selected](t_pdlua* pdlua) {
            pdlua->gfx.pdlua_gfx_select(pdlua, selected);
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
        if (!e.mods.isLeftButtonDown())
            return;

        if (getValue<bool>(object->locked)) {
            auto objectText = getText();
            if (objectText != "pdlua" && objectText != "pdluax") {
                sendMessage("menu-open");
            }
        }
    }

    void receiveObjectMessage(hash32 const symbol, SmallArray<pd::Atom> const& atoms) override
    {
        if (symbol == hash("open_textfile") && atoms.size() >= 1) {
            openTextEditor(File(atoms[0].toString()));
        }
    }

    void getMenuOptions(PopupMenu& menu) override
    {
        auto objectText = getText();
        if (objectText != "pdlua" && objectText != "pdluax") {
            menu.addItem("Open lua editor", [_this = SafePointer(this)] {
                if (!_this)
                    return;
                _this->sendMessage("menu-open");
            });

            menu.addItem("Reload lua object", [_this = SafePointer(this)] {
                if (!_this)
                    return;
                if (auto pdlua = _this->ptr.get<t_pd>()) {
                    // Reload the lua script
                    if (_this->pdluaxSymbol->s_thing)
                        pd_typedmess(_this->pdluaxSymbol->s_thing, gensym("reload"), 0, nullptr);
                    if (_this->pdluaxjitSymbol->s_thing)
                        pd_typedmess(_this->pdluaxjitSymbol->s_thing, gensym("reload"), 0, nullptr);

                    // Recreate this object
                    if (auto patch = _this->cnv->patch.getPointer()) {
                        pd::Interface::recreateTextObject(patch.get(), pdlua.cast<t_gobj>());
                    }
                }
            });
        }
    }

    void openTextEditor(File fileToOpen)
    {
        if (fileToOpen == ProjectInfo::appDataDir.getChildFile("Extra").getChildFile("pdlua").getChildFile("pd.lua")) {
            return;
        }

        if (textEditor) {
            textEditor->toFront(true);
            return;
        }

        if (cnv->editor->openTextEditors.contains(ptr))
            return;

        auto onClose = [_this = SafePointer(this), this, fileToOpen](String const& newText, bool const hasChanged) {
            if (!_this)
                return;
            if (!hasChanged) {
                cnv->editor->openTextEditors.remove_all(ptr);
                textEditor.reset(nullptr);
                return;
            }

            Dialogs::showAskToSaveDialog(
                &saveDialog, textEditor.get(), "", [this, newText, fileToOpen](int const result) mutable {
                    if (result == 2) {
                        fileToOpen.replaceWithText(newText);
                        if (auto pdlua = ptr.get<t_pd>()) {
                            if (pdluaxSymbol->s_thing)
                                pd_typedmess(pdluaxSymbol->s_thing, gensym("reload"), 0, nullptr);
                            if (pdluaxjitSymbol->s_thing)
                                pd_typedmess(pdluaxjitSymbol->s_thing, gensym("reload"), 0, nullptr);
                            // Recreate this object
                            if (auto patch = cnv->patch.getPointer()) {
                                pd::Interface::recreateTextObject(patch.get(), pdlua.cast<t_gobj>());
                            }
                        }
                        cnv->editor->openTextEditors.remove_all(ptr);
                        textEditor.reset(nullptr);
                        cnv->synchronise();
                    }
                    if (result == 1) {
                        cnv->editor->openTextEditors.remove_all(ptr);
                        textEditor.reset(nullptr);
                    }
                },
                15, false);
        };

        auto onSave = [_this = SafePointer(this), this, fileToOpen](String const& newText) {
            if (!_this)
                return;
            fileToOpen.replaceWithText(newText);
            if (auto pdlua = ptr.get<t_pd>()) {
                if (pdluaxSymbol->s_thing) {
                    if (pdluaxSymbol->s_thing)
                        pd_typedmess(pdluaxSymbol->s_thing, gensym("reload"), 0, nullptr);
                    if (pdluaxjitSymbol->s_thing)
                        pd_typedmess(pdluaxjitSymbol->s_thing, gensym("reload"), 0, nullptr);
                }
            }
        };

        auto const scaleFactor = getApproximateScaleFactorForComponent(cnv->editor);
        textEditor.reset(Dialogs::showTextEditorDialog(fileToOpen.loadFileAsString(), "lua: " + getText().toString(), onClose, onSave, scaleFactor, true, fileToOpen));

        if (textEditor)
            cnv->editor->openTextEditors.add_unique(ptr);
    }
};
