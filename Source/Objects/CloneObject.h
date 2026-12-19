/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

extern "C" {
t_glist* clone_get_instance(t_gobj*, int);
int clone_get_n(t_gobj*);
}

class CloneObject final : public TextObjectBase {

    pd::Patch::Ptr subpatch;

public:
    CloneObject(pd::WeakReference const& obj, Object* object)
        : TextObjectBase(obj, object)
    {
        if (auto gobj = ptr.get<t_gobj>()) {
            if (clone_get_n(gobj.get()) > 0) {
                auto* patch = clone_get_instance(gobj.get(), 0);
                subpatch = new pd::Patch(pd::WeakReference(patch, cnv->pd), cnv->pd, false);
            } else {
                subpatch = nullptr;
            }
        } else {
            subpatch = new pd::Patch(nullptr, nullptr, false);
        }
    }

    ~CloneObject() override
    {
        closeOpenedSubpatchers();
    }

    pd::Patch::Ptr getPatch() override
    {
        return subpatch;
    }

    SmallString getText() override
    {
        if (auto clone = ptr.get<t_fake_clone>()) {
            auto const* sym = clone->x_s;

            if (!sym || !sym->s_name)
                return "";

            return SmallString(sym->s_name);
        }

        return { };
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;

        //  If locked and it's a left click
        if (isLocked && !e.mods.isRightButtonDown()) {
            openSubpatch();
        } else {
            TextObjectBase::mouseDown(e);
        }
    }

    void getMenuOptions(PopupMenu& menu) override
    {
        menu.addItem("Open", [_this = SafePointer(this)] { if(_this) _this->openSubpatch(); });
    }
};
