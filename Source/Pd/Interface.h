/*
 // Copyright (c) 2021-2025 Timothy Schoen.
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */

#pragma once

#include "Utility/Containers.h"

extern "C" {
#include <m_pd.h>
#include <m_imp.h>
#include <g_canvas.h>
#include <g_undo.h>
#include <s_stuff.h>
#include <z_libpd.h>

extern int glist_getindex(t_glist* cnv, t_gobj* y);
extern void canvas_savedeclarationsto(t_canvas* x, t_binbuf* b);
extern void canvas_savetemplatesto(t_canvas* x, t_binbuf* b, int wholething);
extern void canvas_saveto(t_canvas* x, t_binbuf* b);
extern void canvas_doclick(t_canvas* x, int xpos, int ypos, int mod, int doit);
extern void canvas_doconnect(t_canvas* x, int xpos, int ypos, int mod, int doit);
extern void set_class_prefix(t_symbol*);
extern void clear_class_loadsym();
}

namespace pd {

// Sometimes, we need to lie to Pd and say a patch has a window to get accurate information
// This scoped helper sets a canvas as current temporarily
struct ScopedCurrentCanvas {
    t_canvas* glist;
    int hadWindow = 0;
    int hadEditor = 0;
    ScopedCurrentCanvas(t_glist* x, bool const mayDeleteObjects = false)
        : glist(x)
    {
        hadWindow = glist->gl_havewindow;
        hadEditor = glist->gl_editor != nullptr;
        // Like canvas_vis(): free the rtexts left in the parent's editor, or deleting objects here leaves them behind
        if (mayDeleteObjects && !hadWindow)
            glist_deletertextsforgraph(glist);
        glist->gl_havewindow = 1;
    }

    ~ScopedCurrentCanvas()
    {
        // Free the rtexts made in the graph's own editor, or closing it later frees them twice
        if (!hadWindow && glist->gl_editor && glist->gl_isgraph && glist->gl_owner && !glist->gl_isclone)
            glist_clearrtexts(glist);
        if (!hadEditor && glist->gl_owner && glist->gl_editor)
            canvas_destroy_editor(glist);
        glist->gl_havewindow = hadWindow;
    }
};

struct Interface {

    static t_canvas* createCanvas(char const* name, char const* path)
    {
        auto* cnv = static_cast<t_canvas*>(libpd_openfile(name, path));
        if (cnv) {
            canvas_vis(cnv, 1.f);
        }
        return cnv;
    }

    static SmallString getObjectClassName(t_pd const* ptr)
    {
        return class_getname(pd_class(ptr));
    }

    static auto* getInstanceEditor()
    {
        struct _instanceeditor {
            t_binbuf* copy_binbuf;
            char* canvas_textcopybuf;
            int canvas_textcopybufsize;
            t_undofn canvas_undo_fn;      /* current undo function if any */
            int canvas_undo_whatnext;     /* whether we can now UNDO or REDO */
            void* canvas_undo_buf;        /* data private to the undo function */
            t_canvas* canvas_undo_canvas; /* which canvas we can undo on */
            char const* canvas_undo_name;
            int canvas_undo_already_set_move;
            double canvas_upclicktime;
            int canvas_upx, canvas_upy;
            int canvas_find_index, canvas_find_wholeword;
            t_binbuf* canvas_findbuf;
            int paste_onset;
            t_canvas* paste_canvas;
            t_glist* canvas_last_glist;
            int canvas_last_glist_x, canvas_last_glist_y;
            t_canvas* canvas_cursorcanvaswas;
            unsigned int canvas_cursorwas;
        };

        return reinterpret_cast<_instanceeditor*>(libpd_this_instance()->pd_gui->i_editor);
    }

    static SmallString getObjectText(t_object const* ptr)
    {
        char* text = nullptr;
        int size = 0;
        binbuf_gettext(ptr->te_binbuf, &text, &size);

        SmallString result(text, static_cast<size_t>(size));
        freebytes(text, static_cast<size_t>(size) * sizeof(char));
        return result;
    }

    static void getObjectBounds(t_canvas* cnv, t_gobj* ptr, int* x, int* y, int* w, int* h)
    {
        ScopedCurrentCanvas scopedCurrent(cnv);

        *x = 0;
        *y = 0;
        *w = 0;
        *h = 0;

        gobj_getrect(ptr, cnv, x, y, w, h);

        *w -= *x;
        *h -= *y;
    }

    static int isTextObject(t_gobj const* obj)
    {
        return obj->g_pd->c_wb == &text_widgetbehavior;
    }

    static void getSearchPaths(char** paths, int* numItems)
    {
        libpd_get_search_paths(paths, numItems);
    }

    static t_object* checkObject(t_pd* obj)
    {
        if (!obj)
            return nullptr;
        return pd_checkobject(obj);
    }

    static t_object* checkObject(t_gobj* obj)
    {
        if (!obj)
            return nullptr;
        return pd_checkobject(&obj->g_pd);
    }

    /* displace the selection by (dx, dy) pixels */
    static void moveObjects(t_canvas* cnv, int const dx, int const dy, SmallArray<t_gobj*> const& objects)
    {
        ScopedCurrentCanvas scopedCurrent(cnv);
        canvas_create_editor(cnv); // Pd may have hidden the canvas before its tab closed

        glist_noselect(cnv);

        for (auto* obj : objects) {
            glist_select(cnv, obj);
        }

        auto* instanceEditor = getInstanceEditor();
        if (!instanceEditor->canvas_undo_already_set_move) {
            canvas_undo_add(cnv, UNDO_MOTION, "motion", canvas_undo_set_move(cnv, 1));
            instanceEditor->canvas_undo_already_set_move = 1;
        }

        int resortin = 0, resortout = 0;
        for (auto* obj : objects) {
            gobj_displace(obj, cnv, dx, dy);

            t_class* cl = pd_class(&obj->g_pd);
            if (cl == vinlet_class)
                resortin = 1;
            else if (cl == voutlet_class)
                resortout = 1;
        }
        if (resortin)
            canvas_resortinlets(cnv);
        if (resortout)
            canvas_resortoutlets(cnv);

        if (cnv->gl_editor->e_selection)
            canvas_dirty(cnv, 1);

        glist_noselect(cnv);

        instanceEditor->canvas_undo_already_set_move = 0;
    }

    static t_gobj* getNewest(t_canvas const* cnv)
    {
        // Regular pd_newest won't work because it doesn't get assigned for some gui components
        t_gobj* y;

        // Get to the last object
        for (y = cnv->gl_list; y && y->g_next; y = y->g_next) {
        }

        return y;
    }

    static void finishRemove(t_canvas* cnv)
    {
        canvas_undo_add(cnv, UNDO_SEQUENCE_END, "clear", nullptr);
        glist_noselect(cnv);
    }

    static void removeObjects(t_canvas* cnv, SmallArray<t_gobj*> const& objects)
    {
        ScopedCurrentCanvas scopedCurrent(cnv, true);
        canvas_create_editor(cnv);

        canvas_undo_add(cnv, UNDO_SEQUENCE_START, "clear", nullptr);

        glist_noselect(cnv);

        for (auto* obj : objects) {
            glist_select(cnv, obj);
        }

        canvas_undo_add(cnv, UNDO_CUT, "clear",
            canvas_undo_set_cut(cnv, 2));

        int const dspstate = canvas_suspend_dsp();

        /* if text is selected, deselecting it might remake the
         object. So we deselect it and hunt for a "new" object on
         the glist to reselect. */
        if (cnv->gl_editor && cnv->gl_editor->e_textedfor) {
            // t_gobj *selwas = x->gl_editor->e_selection->sel_what;
            libpd_this_instance()->pd_newest = nullptr;
            glist_noselect(cnv);
            if (libpd_this_instance()->pd_newest) {
                for (auto* y = cnv->gl_list; y; y = y->g_next)
                    if (&y->g_pd == libpd_this_instance()->pd_newest)
                        glist_select(cnv, y);
            }
        }

        for (auto* obj : objects) {
            glist_delete(cnv, obj);
        }

        canvas_resume_dsp(dspstate);
        canvas_dirty(cnv, 1);
    }

    static void setConnectionPath(t_canvas* cnv, t_outconnect* oc, t_object* src, int const nout, t_object* sink, int const nin, t_symbol* new_connection_path)
    {
        canvas_undo_add(cnv, UNDO_CONNECTION_PATH, "ConnectionPath", canvas_undo_set_connection_path(cnv, canvas_getindex(cnv, &src->ob_g), nout, canvas_getindex(cnv, &sink->ob_g), nin, outconnect_get_path_data(oc), new_connection_path));
        outconnect_set_path_data(oc, new_connection_path);
        canvas_dirty(cnv, 1);
    }

    static char const* copy(t_canvas* cnv, int* size, SmallArray<t_gobj*> const& objects)
    {
        ScopedCurrentCanvas scopedCurrent(cnv);
        canvas_create_editor(cnv);
        glist_noselect(cnv);

        for (auto* obj : objects) {
            glist_select(cnv, obj);
        }

        canvas_setcurrent(cnv);
        pd_typedmess(reinterpret_cast<t_pd*>(cnv), gensym("copy"), 0, nullptr);
        canvas_unsetcurrent(cnv);

        char* text;
        int len;
        binbuf_gettext(getInstanceEditor()->copy_binbuf, &text, &len);
        *size = len;

        glist_noselect(cnv);

        return text;
    }

    static t_symbol* getUnusedArrayName()
    {
        sys_lock();
        char arraybuf[80] = { };
        for (int gcount = 1; gcount < 1000; gcount++) {
            snprintf(arraybuf, 80, "array%d", gcount);
            if (!pd_findbyclass(gensym(arraybuf), garray_class))
                break;
        }
        sys_unlock();

        return gensym(arraybuf);
    }

    static void selectConnection(t_canvas* cnv, t_outconnect const* connection)
    {
        auto* ed = cnv->gl_editor;
        t_linetraverser t;
        linetraverser_start(&t, cnv);

        while (auto const* oc = linetraverser_next_nosize(&t)) {
            if (oc == connection) {
                ed->e_selectedline = 1;
                ed->e_selectline_index1 = canvas_getindex(cnv, &t.tr_ob->ob_g);
                ed->e_selectline_outno = t.tr_outno;
                ed->e_selectline_index2 = canvas_getindex(cnv, &t.tr_ob2->ob_g);
                ed->e_selectline_inno = t.tr_inno;
                return;
            }
        }

        ed->e_selectedline = 0;
    }

    static void connectSelection(t_canvas* cnv, SmallArray<t_gobj*> const& objects, t_outconnect const* connection)
    {
        ScopedCurrentCanvas scopedCurrent(cnv);
        canvas_create_editor(cnv);
        glist_noselect(cnv);

        for (auto* obj : objects) {
            glist_select(cnv, obj);
        }

        selectConnection(cnv, connection);

        canvas_setcurrent(cnv);
        pd_typedmess(reinterpret_cast<t_pd*>(cnv), gensym("connect_selection"), 0, nullptr);
        canvas_unsetcurrent(cnv);

        glist_noselect(cnv);
    }

    static void tidy(t_canvas* cnv, SmallArray<t_gobj*> const& objects)
    {
        ScopedCurrentCanvas scopedCurrent(cnv);
        canvas_create_editor(cnv);
        glist_noselect(cnv);

        for (auto* obj : objects) {
            glist_select(cnv, obj);
        }

        canvas_setcurrent(cnv);
        pd_typedmess(reinterpret_cast<t_pd*>(cnv), gensym("tidy"), 0, nullptr);
        canvas_unsetcurrent(cnv);

        glist_noselect(cnv);
    }

    static void swapConnections(t_canvas* cnv, t_outconnect const* clicked, t_outconnect const* selected)
    {
        int in1 = -1, in1_idx = 0, in2 = -1, in2_idx = 0;
        int out1 = -1, out1_idx = 0, out2 = -1, out2_idx = 0;

        t_linetraverser t;
        linetraverser_start(&t, cnv);

        int numFound = 0;
        while (auto const* oc = linetraverser_next_nosize(&t)) {
            if (oc == clicked) {
                out1 = canvas_getindex(cnv, &t.tr_ob->ob_g);
                out1_idx = t.tr_outno;
                in1 = canvas_getindex(cnv, &t.tr_ob2->ob_g);
                in1_idx = t.tr_inno;
                numFound++;
            } else if (oc == selected) {
                out2 = canvas_getindex(cnv, &t.tr_ob->ob_g);
                out2_idx = t.tr_outno;
                in2 = canvas_getindex(cnv, &t.tr_ob2->ob_g);
                in2_idx = t.tr_inno;
                numFound++;
            }
        }
        if (numFound != 2)
            return;

        auto disconnectWithUndo = [](t_canvas* x, t_float const index1, t_float const outno, t_float const index2, t_float const inno, t_symbol* connection_path) {
            canvas_disconnect(x, index1, outno, index2, inno);
            canvas_undo_add(x, UNDO_DISCONNECT, "disconnect", canvas_undo_set_disconnect(x, index1, outno, index2, inno, connection_path));
        };

        auto connectWithUndo = [](t_canvas* x, t_float const index1, t_float const outno, t_float const index2, t_float const inno) {
            canvas_connect_expandargs(x, index1, outno, index2, inno, gensym("empty"));
            canvas_undo_add(x, UNDO_CONNECT, "connect", canvas_undo_set_connect(x, index1, outno, index2, inno, gensym("empty")));
        };

        if (out1 != -1 && out2 != -1 && in1 != -1 && in2 != -1) {
            canvas_undo_add(cnv, UNDO_SEQUENCE_START, "reconnect", nullptr);
            disconnectWithUndo(cnv, out2, out2_idx, in2, in2_idx, gensym("empty"));
            disconnectWithUndo(cnv, out1, out1_idx, in1, in1_idx, gensym("empty"));
            connectWithUndo(cnv, out1, out1_idx, in2, in2_idx);
            connectWithUndo(cnv, out2, out2_idx, in1, in1_idx);
            canvas_undo_add(cnv, UNDO_SEQUENCE_END, "reconnect", nullptr);
        }

        glist_noselect(cnv);
    }

    static t_gobj* triggerize(t_canvas* cnv, SmallArray<t_gobj*> const& objects, t_outconnect const* connection)
    {
        ScopedCurrentCanvas scopedCurrent(cnv);
        canvas_create_editor(cnv);
        glist_noselect(cnv);

        for (auto* obj : objects) {
            glist_select(cnv, obj);
        }

        selectConnection(cnv, connection);

        canvas_setcurrent(cnv);
        pd_typedmess(reinterpret_cast<t_pd*>(cnv), gensym("triggerize"), 0, nullptr);
        canvas_unsetcurrent(cnv);

        auto* selection = cnv->gl_editor->e_selection ? cnv->gl_editor->e_selection->sel_what : nullptr;
        glist_noselect(cnv);

        return selection;
    }

    static void paste(t_canvas* cnv, char const* buf)
    {
        ScopedCurrentCanvas scopedCurrent(cnv);
        canvas_create_editor(cnv);

        auto atoms = std::vector<t_atom>(strlen(buf));
        for(int c = 0; c < atoms.size(); c++)
            SETFLOAT(&atoms[c], static_cast<float>(buf[c]));

        t_atom start = {.a_type = A_FLOAT, .a_w = {-1.0f}};
        t_atom end = {.a_type = A_FLOAT, .a_w = {-2.0f}};

        canvas_setcurrent(cnv);
        pd_typedmess(reinterpret_cast<t_pd*>(cnv), gensym("pastechars"), 1, &start);
        pd_typedmess(reinterpret_cast<t_pd*>(cnv), gensym("pastechars"), atoms.size(), atoms.data());
        pd_typedmess(reinterpret_cast<t_pd*>(cnv), gensym("pastechars"), 1, &end);
        canvas_unsetcurrent(cnv);
    }

    static void undo(t_canvas* cnv)
    {
        ScopedCurrentCanvas scopedCurrent(cnv, true);
        canvas_create_editor(cnv);

        canvas_setcurrent(cnv);
        pd_typedmess(reinterpret_cast<t_pd*>(cnv), gensym("undo"), 0, nullptr);
        glist_noselect(cnv);
        canvas_unsetcurrent(cnv);
    }

    static void redo(t_canvas* cnv)
    {
        // Temporary fix... might cause us to miss a loadbang when recreating a canvas
        libpd_this_instance()->pd_newest = nullptr;
        ScopedCurrentCanvas scopedCurrent(cnv, true);
        canvas_create_editor(cnv);

        canvas_setcurrent(cnv);
        pd_typedmess(reinterpret_cast<t_pd*>(cnv), gensym("redo"), 0, nullptr);
        glist_noselect(cnv);
        canvas_unsetcurrent(cnv);
    }

    static void toFront(t_canvas* cnv, t_gobj* obj)
    {
        arrangeObject(cnv, obj, 1);
    }

    static void moveForward(t_canvas* cnv, t_gobj* obj)
    {
        arrangeObjectOneStep(cnv, obj, 1);
    }

    static void moveBackward(t_canvas* cnv, t_gobj* obj)
    {
        arrangeObjectOneStep(cnv, obj, 0);
    }

    static void toBack(t_canvas* cnv, t_gobj* obj)
    {
        arrangeObject(cnv, obj, 0);
    }

    static void duplicateSelection(t_canvas* cnv, SmallArray<t_gobj*> const& objects, t_outconnect const* connection)
    {
        ScopedCurrentCanvas scopedCurrent(cnv);
        canvas_create_editor(cnv);
        glist_noselect(cnv);

        for (auto* obj : objects) {
            glist_select(cnv, obj);
        }

        selectConnection(cnv, connection);

        canvas_setcurrent(cnv);
        pd_typedmess(reinterpret_cast<t_pd*>(cnv), gensym("duplicate"), 0, nullptr);
        canvas_unsetcurrent(cnv);
    }

    static void shiftAutopatch(t_canvas* cnv, t_gobj* inObj, int const inletIndex, t_gobj* outObj, int const outletIndex, SmallArray<t_gobj*> selectedObjects, t_outconnect const* connection)
    {
        ScopedCurrentCanvas scopedCurrent(cnv);
        canvas_create_editor(cnv);

        auto getRawObjectBounds = [](t_canvas* cnv, t_gobj* obj) -> Rectangle<int> {
            int x1, y1, x2, y2;
            gobj_getrect(obj, cnv, &x1, &y1, &x2, &y2);
            return Rectangle<int>(x1, y1, x2 - x1, y2 - y1);
        };

        auto const outObjBounds = getRawObjectBounds(cnv, outObj);
        auto const inObjBounds = getRawObjectBounds(cnv, inObj);

        auto const numOutlets = obj_noutlets(pd::Interface::checkObject(outObj));
        auto const numInlets = obj_ninlets(pd::Interface::checkObject(inObj));

        // An x position that pure-data maps back to this iolet, so we can just let it take care of autopatching
        auto ioletPosX = [](Rectangle<int> const bounds, int const index, int const numIolets) {
            return bounds.getX() + (numIolets > 1 ? std::clamp(bounds.getWidth() * index / (numIolets - 1), 0, std::max(bounds.getWidth() - 1, 0)) : 0);
        };
        auto const outletPosX = ioletPosX(outObjBounds, outletIndex, numOutlets);
        auto const inletPosX = ioletPosX(inObjBounds, inletIndex, numInlets);

        auto const editWas = cnv->gl_edit;
        cnv->gl_edit = 1;

        // Simulate click on inlet
        canvas_doclick(cnv, outletPosX, outObjBounds.getY(), 0, 0);

        // Set selection
        glist_noselect(cnv);

        for (auto* obj : selectedObjects) {
            glist_select(cnv, obj);
        }

        selectConnection(cnv, connection);

        // Create connection with shift key down
        canvas_doconnect(cnv, inletPosX, inObjBounds.getY(), 1, 1);

        // Deselect all
        glist_noselect(cnv);
        cnv->gl_edit = editWas;
        cnv->gl_editor->e_onmotion = MA_NONE;
    }

    /* save a "root" canvas to a file; cf. canvas_saveto() which saves the
     body (and which is called recursively.) */
    static void saveToFile(t_canvas* cnv, t_symbol* filename, t_symbol* dir)
    {
        t_binbuf* b = binbuf_new();
        canvas_savetemplatesto(cnv, b, 1);
        canvas_saveto(cnv, b);
        errno = 0;
        if (binbuf_write(b, filename->s_name, dir->s_name, 0))
            post("%s/%s: %s", dir->s_name, filename->s_name,
                errno ? strerror(errno) : "write failed");
        else {
            /* if not an abstraction, reset title bar and directory */
            if (!cnv->gl_owner) {
                canvas_rename(cnv, filename, dir);
                /* update window list in case Save As changed the window name */
                canvas_updatewindowlist();
            }
            post("saved to: %s/%s", dir->s_name, filename->s_name);
            canvas_dirty(cnv, 0);
        }
        binbuf_free(b);
    }

    static t_gobj* createObject(t_canvas* cnv, t_symbol* s, int const argc, t_atom* argv)
    {
        canvas_setcurrent(cnv);
        pd_typedmess(reinterpret_cast<t_pd*>(cnv), s, argc, argv);

        canvas_undo_add(cnv, UNDO_SEQUENCE_START, "create", nullptr);

        canvas_undo_add(cnv, UNDO_CREATE, "create",
            canvas_undo_set_create(cnv));

        t_gobj* new_object = getNewest(cnv);

        if (new_object) {
            if (pd_class(&new_object->g_pd) == canvas_class)
                canvas_loadbang(reinterpret_cast<t_canvas*>(new_object));
            else if (zgetfn(&new_object->g_pd, gensym("loadbang")))
                vmess(&new_object->g_pd, gensym("loadbang"), "f", LB_LOAD);

            // This is needed since object creation happens in 2 undo steps in pd-vanilla, but is only 1 undo step in plugdata
            int const pos = glist_getindex(cnv, new_object);
            canvas_undo_add(glist_getcanvas(cnv), UNDO_RECREATE, "recreate",
                canvas_undo_set_recreate(cnv,
                    new_object, pos));
        }

        canvas_undo_add(cnv, UNDO_SEQUENCE_END, "create", nullptr);

        canvas_unsetcurrent(cnv);

        glist_noselect(cnv);
        canvas_dirty(cnv, 1);

        return new_object;
    }

    // Can recreate any object of type t_text
    static void recreateTextObject(t_canvas* cnv, t_gobj* obj)
    {
        if (auto const* textObject = checkObject(obj)) {
            char* text = nullptr;
            int len = 0;

            binbuf_gettext(textObject->te_binbuf, &text, &len);
            renameObject(cnv, obj, text, len);
        }
    }

    static void renameObject(t_canvas* cnv, t_gobj* obj, char const* buf, size_t const bufsize)
    {
        struct _fake_rtext {
            char* x_buf;           /*-- raw byte string, assumed UTF-8 encoded (moo) --*/
            int x_bufsize;         /*-- byte length --*/
            int x_selstart;        /*-- byte offset --*/
            int x_selend;          /*-- byte offset --*/
            int x_active;          /* 1 if 'actively' editing */
            int x_dragfrom;        /* character onset we're dragging from */
            t_text* x_text;        /* owner, if a text box */
            t_scalar* x_scalar;    /* associated scalar, otherwise */
            t_word* x_words;       /* ... and if so, associated data */
            t_gobj* x_drawtext;    /* ... and the drawing instruction */
            t_glist* x_glist;      /* glist owner belongs to */
            unsigned int x_color;  /* (A)RGB value */
            char x_tag[50];        /* tag for gui */
            struct _rtext* x_next; /* next in editor list */
            int x_xpix;            /* (x,y) origin in pixels */
            int x_ypix;
            int x_pixwidth;
            int x_pixheight;
        };

        ScopedCurrentCanvas scopedCurrent(cnv, true); // deselecting the object retypes it, which deletes it
        auto const wasEditMode = cnv->gl_edit;
        canvas_editmode(cnv, 1);

        glist_noselect(cnv);
        glist_select(cnv, obj);

        auto* fuddy = reinterpret_cast<_fake_rtext*>(glist_getrtext(cnv, reinterpret_cast<t_text*>(obj), 0));
        cnv->gl_editor->e_textedfor = reinterpret_cast<t_rtext*>(fuddy);

        // Pd keeps a hidden null byte after x_buf for its UTF-8 functions
        fuddy->x_buf = static_cast<char*>(resizebytes(fuddy->x_buf, fuddy->x_bufsize + 1, bufsize + 1));

        strncpy(fuddy->x_buf, buf, bufsize);
        fuddy->x_buf[bufsize] = 0;
        fuddy->x_bufsize = bufsize;

        cnv->gl_editor->e_textdirty = 1;

        glist_deselect(cnv, obj);

        cnv->gl_editor->e_textedfor = nullptr;
        cnv->gl_editor->e_textdirty = 0;

        canvas_editmode(cnv, wasEditMode);
        canvas_dirty(cnv, 1);
    }

    static int getUndoSize(t_canvas* cnv)
    {
        auto const* undo = canvas_undo_get(cnv)->u_queue;

        int count = 0;
        while (undo) {
            count++;
            undo = undo->next;
        }
        return count;
    }

    // Can probably be used as a general purpose undo action on an object?
    static void undoApply(t_canvas* cnv, t_gobj* obj)
    {
        ScopedCurrentCanvas scopedCurrent(cnv);
        canvas_create_editor(cnv); // Pd copies the object through the editor's selection
        canvas_undo_add(cnv, UNDO_APPLY, "props",
            canvas_undo_set_apply(cnv, glist_getindex(cnv, obj)));
    }

    static void moveObject(t_canvas* cnv, t_gobj* obj, int const x, int const y)
    {
        ScopedCurrentCanvas scopedCurrent(cnv);

        auto* instanceEditor = getInstanceEditor();
        if (!instanceEditor->canvas_undo_already_set_move) {
            // canvas_undo_add(cnv, UNDO_MOTION, "motion", canvas_undo_set_move(cnv, 0));
            instanceEditor->canvas_undo_already_set_move = 1;
        }

        if (obj->g_pd->c_wb && obj->g_pd->c_wb->w_getrectfn && obj->g_pd->c_wb->w_displacefn) {
            int x1, y1, x2, y2;

            (*obj->g_pd->c_wb->w_getrectfn)(obj, cnv, &x1, &y1, &x2, &y2);
            (*obj->g_pd->c_wb->w_displacefn)(obj, cnv, x - x1, y - y1);
        }

        instanceEditor->canvas_undo_already_set_move = 0;
    }

    static bool canConnect(t_canvas* cnv, t_object* src, int const nout, t_object* sink, int const nin)
    {
        if (!src || !sink || sink == src) /* do source and sink exist (and are not the same)?*/
            return false;
        if (nin >= obj_ninlets(sink) || nout >= obj_noutlets(src)) /* do the requested iolets exist? */
            return false;
        if (canvas_isconnected(cnv, src, nout, sink, nin)) /* are the objects already connected? */
            return false;

        return !obj_issignaloutlet(src, nout) || obj_issignalinlet(sink, nin); /* are the iolets compatible? */
    }

    static t_outconnect* createConnection(t_canvas* cnv, t_object* src, int const nout, t_object* sink, int const nin)
    {
        t_outconnect* oc = tryConnect(cnv, src, nout, sink, nin);
        glist_noselect(cnv);
        return oc;
    }

    static int hasConnection(t_canvas* cnv, t_object* src, int const nout, t_object* sink, int const nin)
    {
        return canvas_isconnected(cnv, src, nout, sink, nin);
    }

    static void removeConnection(t_canvas* cnv, t_object* src, int const nout, t_object* sink, int const nin, t_symbol* connection_path)
    {
        if (!pd::Interface::hasConnection(cnv, src, nout, sink, nin)) {
            bug("non-existent connection");
            return;
        }

        obj_disconnect(src, nout, sink, nin);

        int const dest_i = canvas_getindex(cnv, &sink->te_g);
        int const src_i = canvas_getindex(cnv, &src->te_g);

        canvas_undo_add(cnv, UNDO_DISCONNECT, "disconnect", canvas_undo_set_disconnect(cnv, src_i, nout, dest_i, nin, connection_path));
        glist_noselect(cnv);

        canvas_dirty(cnv, 1);
    }

    static String getBinbufText(t_binbuf* binbuf)
    {
        char* buf;
        int bufsize;
        binbuf_gettext(binbuf, &buf, &bufsize);
        binbuf_free(binbuf);
        auto content = String::fromUTF8(buf, static_cast<size_t>(bufsize));
        freebytes(buf, static_cast<size_t>(bufsize) * sizeof(char));
        return content;
    }

    // The canvas's content as Pd would save it. Use this part locked, getBinbufText can run without lock
    static t_binbuf* getCanvasBinbuf(t_canvas* cnv)
    {
        t_binbuf* b = binbuf_new();

        t_linetraverser t;
        t_outconnect* oc;

        /* subpatch */
        if (cnv->gl_owner && !cnv->gl_env) {
            /* have to go to original binbuf to find out how we were named. */
            t_binbuf* bz = binbuf_new();
            binbuf_addbinbuf(bz, cnv->gl_obj.ob_binbuf);
            t_symbol* patchsym = atom_getsymbolarg(1, binbuf_getnatom(bz), binbuf_getvec(bz));
            binbuf_free(bz);
            binbuf_addv(b, "ssiiiisi;", gensym("#N"), gensym("canvas"),
                cnv->gl_screenx1,
                cnv->gl_screeny1,
                cnv->gl_screenx2 - cnv->gl_screenx1,
                cnv->gl_screeny2 - cnv->gl_screeny1,
                patchsym != gensym("") ? patchsym : gensym("(subpatch)"),
                cnv->gl_mapped);
        }
        /* root or abstraction */
        else {
            binbuf_addv(b, "ssiiiii;", gensym("#N"), gensym("canvas"),
                cnv->gl_screenx1,
                cnv->gl_screeny1,
                cnv->gl_screenx2 - cnv->gl_screenx1,
                cnv->gl_screeny2 - cnv->gl_screeny1,
                cnv->gl_font);
            canvas_savedeclarationsto(cnv, b);
            canvas_savetemplatesto(cnv, b, 1);
        }
        for (t_gobj* y = cnv->gl_list; y; y = y->g_next)
            gobj_save(y, b);

        SmallArray<std::pair<t_gobj*, int>, 256> index;
        int nobj = 0;
        for (t_gobj* y = cnv->gl_list; y; y = y->g_next)
            index.add({ y, nobj++ });
        std::sort(index.begin(), index.end(), [](auto const& a, auto const& b) { return std::less<t_gobj*>()(a.first, b.first); });

        t_gobj* src = cnv->gl_list;
        int srcno = 0;
        linetraverser_start(&t, cnv);
        while ((oc = linetraverser_next_nosize(&t))) {
            for (; src != &t.tr_ob->ob_g; src = src->g_next)
                srcno++;
            t_gobj* sink = &t.tr_ob2->ob_g;
            auto const it = std::lower_bound(index.begin(), index.end(), sink, [](auto const& a, t_gobj* b) { return std::less<t_gobj*>()(a.first, b); });
            int const sinkno = it != index.end() && it->first == sink ? it->second : nobj;
            if (t.outconnect_path_info == gensym("empty")) {
                binbuf_addv(b, "ssiiii;", gensym("#X"), gensym("connect"),
                    srcno, t.tr_outno, sinkno, t.tr_inno);
            } else {
                binbuf_addv(b, "ssiiiis;", gensym("#X"), gensym("connect"),
                    srcno, t.tr_outno, sinkno, t.tr_inno, t.outconnect_path_info);
            }
        }
        /* unless everything is the default (as in ordinary subpatches)
        print out a "coords" message to set up the coordinate systems */
        if (cnv->gl_isgraph || cnv->gl_x1 || cnv->gl_y1 || cnv->gl_x2 != 1.0f || cnv->gl_y2 != 1.0f || cnv->gl_pixwidth || cnv->gl_pixheight) {
            if (cnv->gl_isgraph && cnv->gl_goprect)
                /* if we have a graph-on-parent rectangle, we're new style.
                The format is arranged so
                that old versions of Pd can at least do something with it. */
                binbuf_addv(b, "ssfffffffff;", gensym("#X"), gensym("coords"),
                    cnv->gl_x1, cnv->gl_y1,
                    cnv->gl_x2, cnv->gl_y2,
                    static_cast<t_float>(cnv->gl_pixwidth), static_cast<t_float>(cnv->gl_pixheight),
                    static_cast<t_float>(cnv->gl_hidetext ? 2. : 1.),
                    static_cast<t_float>(cnv->gl_xmargin), static_cast<t_float>(cnv->gl_ymargin));
            /* otherwise write in 0.38-compatible form */
            else
                binbuf_addv(b, "ssfffffff;", gensym("#X"), gensym("coords"),
                    cnv->gl_x1, cnv->gl_y1,
                    cnv->gl_x2, cnv->gl_y2,
                    static_cast<t_float>(cnv->gl_pixwidth), static_cast<t_float>(cnv->gl_pixheight),
                    static_cast<t_float>(cnv->gl_isgraph));
        }

        return b;
    }

    static int numOutlets(t_object const* x)
    {
        return obj_noutlets(x);
    }

    static int numInlets(t_object const* x)
    {
        return obj_ninlets(x);
    }

    static int isSignalInlet(t_object const* x, int const m)
    {
        return obj_issignalinlet(x, m);
    }

    static int isSignalOutlet(t_object const* x, int const m)
    {
        return obj_issignaloutlet(x, m);
    }

private:
    static void arrangeObject(t_canvas* cnv, t_gobj* obj, int const to_front)
    {
        t_gobj* y_begin = cnv->gl_list;
        t_gobj* y_end = y_begin;

        while (y_end->g_next) {
            y_end = y_end->g_next;
        }

        // This will create an undo action, even if the object is already in the right position
        // Skipping the undo action if the object is alraedy in the right position would be confusing
        canvas_undo_add(cnv, UNDO_ARRANGE, "arrange",
            canvas_undo_set_arrange(cnv, obj, to_front));

        int const oldidx = glist_getindex(cnv, obj) - 1;

        // Check for an object before ours
        t_gobj* oldy_prev = nullptr;
        int indx = 0;
        for (oldy_prev = y_begin; oldy_prev; oldy_prev = oldy_prev->g_next, indx++) {
            if (indx == oldidx) {
                break;
            }
        }

        // If there is an object after ours
        t_gobj* oldy_next = obj->g_next ? obj->g_next : nullptr;

        if (to_front) {

            // Already in the right place
            if (obj == y_end)
                return;

            // Put the object at the end of the cue
            y_end->g_next = obj;
            obj->g_next = nullptr;

            // now fix links in the hole made in the list due to moving of the oldy
            // (we know there is oldy_next as y_end != oldy in canvas_done_popup)

            if (oldy_prev) // there is indeed more before the oldy position
                oldy_prev->g_next = oldy_next;
            else
                cnv->gl_list = oldy_next;
        } else {

            // Already in the right place
            if (obj == y_begin)
                return;

            // If there is an object after ours
            if (obj->g_next)
                oldy_next = obj->g_next;

            cnv->gl_list = obj;    /* put it to the beginning of the cue */
            obj->g_next = y_begin; /* make it point to the old beginning */

            /* now fix links in the hole made in the list due to moving of the oldy
             * (we know there is oldy_prev as y_begin != oldy in canvas_done_popup)
             */
            if (oldy_prev) {
                if (oldy_next) /* there is indeed more after oldy position */
                    oldy_prev->g_next = oldy_next;
                else
                    oldy_prev->g_next = nullptr; /* oldy was the last in the cue */
            }
        }

        glist_noselect(cnv);
        canvas_dirty(cnv, 1);
    }

    static void arrangeObjectOneStep(t_canvas* cnv, t_gobj* obj, int const forward)
    {
        t_gobj* y_begin = cnv->gl_list;
        int const current_idx = glist_getindex(cnv, obj);

        // Already at the end or beginning
        if (forward ? !obj->g_next : current_idx == 0)
            return;

        canvas_undo_add(cnv, UNDO_ARRANGE, "arrange",
            canvas_undo_set_arrange_index(cnv, obj, current_idx + (forward ? 1 : -1)));

        // Find the previous object
        t_gobj* prev_obj;
        int indx = 0;
        for (prev_obj = y_begin; prev_obj; prev_obj = prev_obj->g_next, indx++) {
            if (indx == current_idx - 1) {
                break;
            }
        }

        // If there is an object after ours
        t_gobj* next_obj = obj->g_next ? obj->g_next : nullptr;

        if (forward) {
            // Swap positions with the next object
            if (next_obj) {
                obj->g_next = next_obj->g_next;
                next_obj->g_next = obj;
                if (prev_obj) {
                    prev_obj->g_next = next_obj;
                } else {
                    cnv->gl_list = next_obj;
                }
            }
        } else {
            t_gobj* prev_prev = nullptr;
            int prev_indx = 0;
            for (prev_prev = y_begin; prev_prev; prev_prev = prev_prev->g_next, prev_indx++) {
                if (prev_indx == current_idx - 2) {
                    break;
                }
            }

            if (prev_prev) {
                prev_prev->g_next = obj;
            } else {
                cnv->gl_list = obj;
            }

            obj->g_next = prev_obj;

            if (next_obj) {
                prev_obj->g_next = next_obj;
            } else {
                prev_obj->g_next = nullptr;
            }
        }

        glist_noselect(cnv);
        canvas_dirty(cnv, 1);
    }

    static t_outconnect* tryConnect(t_canvas* cnv, t_object* src, int const nout, t_object* sink, int const nin)
    {
        if (canConnect(cnv, src, nout, sink, nin)) {
            if (t_outconnect* oc = obj_connect(src, nout, sink, nin)) {

                canvas_undo_add(cnv, UNDO_CONNECT, "connect", canvas_undo_set_connect(cnv, canvas_getindex(cnv, &src->ob_g), nout, canvas_getindex(cnv, &sink->ob_g), nin, gensym("empty")));

                canvas_dirty(cnv, 1);
                return oc;
            }
        }
        return nullptr;
    }
};

} // namespace pd
