/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

class PictureObject final : public ObjectBase
    , public AsyncUpdater {

    Value filename = SynchronousValue();
    Value gate = SynchronousValue();
    Value outline = SynchronousValue();
    Value reportSize = SynchronousValue();
    Value sendSymbol = SynchronousValue();
    Value receiveSymbol = SynchronousValue();

    File imageFile;
    Image img;
    NVGImage imageBuffer;
    bool imageNeedsReload = false;
    int offsetX = 0, offsetY = 0;

public:
    PictureObject(pd::WeakReference const& ptr, Object* object)
        : ObjectBase(ptr, object)
    {
        objectParameters.addParamString("File", cGeneral, &filename, "");
        objectParameters.addParamBool("Gate", cGeneral, &gate, { "No", "Yes" }, 0);
        objectParameters.addParamBool("Outline", cAppearance, &outline, { "No", "Yes" }, 0);
        objectParameters.addParamBool("Report Size", cAppearance, &reportSize, { "No", "Yes" }, 0);
        objectParameters.addParamReceiveSymbol(&receiveSymbol);
        objectParameters.addParamSendSymbol(&sendSymbol);
    }

    ~PictureObject() override
    {
    }

    void handleAsyncUpdate() override
    {
        openFile(filename.toString());
    }

    bool isTransparent() override
    {
        return true;
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;

        if (getValue<bool>(gate)) {
            if (auto pic = ptr.get<t_fake_pic>()) {
                outlet_float(pic->x_outlet, 1.0f);
                if (pic->x_send != gensym("") && pic->x_send->s_thing)
                    pd_float(pic->x_send->s_thing, 1.0f);
            }
        } else {
            if (auto pic = ptr.get<t_fake_pic>()) {
                outlet_bang(pic->x_outlet);
                if (pic->x_send != gensym("") && pic->x_send->s_thing)
                    pd_bang(pic->x_send->s_thing);
            }
        }
    }

    void mouseUp(MouseEvent const& e) override
    {
        if (getValue<bool>(gate)) {
            if (auto pic = ptr.get<t_fake_pic>()) {
                outlet_float(pic->x_outlet, 0.0f);
                if (pic->x_send != gensym("") && pic->x_send->s_thing)
                    pd_float(pic->x_send->s_thing, 0.0f);
            }
        }
    }

    void update() override
    {
        if (auto pic = ptr.get<t_fake_pic>()) {
            if (pic->x_filename) {
                auto newFilename = String::fromUTF8(pic->x_filename->s_name);
                if(newFilename != filename || !imageBuffer.isValid()) {
                    filename = newFilename;
                    triggerAsyncUpdate();
                }
            }

            gate = pic->x_gate;
            outline = pic->x_outline;
            reportSize = pic->x_size;

            auto sndSym = pic->x_snd_set ? String::fromUTF8(pic->x_snd_raw->s_name) : getBinbufSymbol(3);
            auto rcvSym = pic->x_rcv_set ? String::fromUTF8(pic->x_rcv_raw->s_name) : getBinbufSymbol(4);

            sendSymbol = sndSym != "empty" ? sndSym : "";
            receiveSymbol = rcvSym != "empty" ? rcvSym : "";

            offsetX = pic->x_offset_x;
            offsetY = pic->x_offset_y;
        }

        repaint();
        object->updateIolets();
    }

    void receiveObjectMessage(hash32 const symbol, SmallArray<pd::Atom> const& atoms) override
    {
        switch (symbol) {
        case hash("gate"):
        case hash("offset"):
        case hash("outline"):
        case hash("open"):
        case hash("size"):
        case hash("send"):
        case hash("receive"): {
            updateProperties();
            break;
        }
        default:
            break;
        }
    }

    bool hideInlet() override
    {
        auto const rSymbol = receiveSymbol.toString();
        return rSymbol.isNotEmpty() && rSymbol != "empty";
    }

    bool hideOutlet() override
    {
        auto const sSymbol = sendSymbol.toString();
        return sSymbol.isNotEmpty() && sSymbol != "empty";
    }

    void updateImage(NVGcontext* nvg)
    {
        if (!img.isValid() && File(imageFile).existsAsFile()) {
            img = ImageFileFormat::loadFrom(imageFile).convertedToFormat(Image::ARGB);
        }

        if (img.isValid()) {
            imageBuffer.deleteImage();
            imageBuffer.loadJUCEImage(nvg, img, false, true);
        }

        img = Image(); // Clear image from CPU memory after upload

        imageNeedsReload = false;
    }

    void render(NVGcontext* nvg) override
    {
        auto const& colours = getThemeColours();

        handleUpdateNowIfNeeded();

        if (imageNeedsReload || !imageBuffer.isValid())
            updateImage(nvg);

        auto const b = getLocalBounds().toFloat();

        NVGScopedState scopedState(nvg);
        nanovg::nvgIntersectScissor(nvg, 0, 0, getWidth(), getHeight());

        if (!imageBuffer.isValid()) {
            Fonts::drawText(cnv->editor->getNanoLLGC(), "?", b, Fonts::getDefaultFont().withHeight(20), colours.canvasTextColour, Justification::centred);
        } else {
            NVGScopedState scopedState(nvg);
            nanovg::nvgTranslate(nvg, offsetX, offsetY);
            imageBuffer.render(nvg, getLocalBounds());
        }

        bool const selected = object->isSelected() && !cnv->isGraph;
        auto const outlineColour = selected ? colours.objectSelectedOutlineColour : colours.objectOutlineColour;

        if (getValue<bool>(outline)) {
            nanovg::nvgDrawRoundedRect(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(), nanovg::nvgRGBA(0, 0, 0, 0), nvgColour(outlineColour), getPlugDataLook(*this).getObjectCornerRadius());
        }
    }

    void propertyChanged(Value& value) override
    {
        if (value.refersToSameSourceAs(filename)) {
            triggerAsyncUpdate();
        } else if (value.refersToSameSourceAs(gate)) {
            if (auto pic = ptr.get<t_fake_pic>())
                pic->x_gate = getValue<int>(gate);
        } else if (value.refersToSameSourceAs(outline)) {
            if (auto pic = ptr.get<t_fake_pic>())
                pic->x_outline = getValue<int>(outline);
        } else if (value.refersToSameSourceAs(reportSize)) {
            if (auto pic = ptr.get<t_fake_pic>())
                pic->x_size = getValue<int>(reportSize);
        } else if (value.refersToSameSourceAs(sendSymbol)) {
            auto symbol = sendSymbol.toString();
            if (symbol.isEmpty())
                symbol = "empty";
            sendMessage("send", { pd->generateSymbol(symbol) });
            object->updateIolets();
        } else if (value.refersToSameSourceAs(receiveSymbol)) {
            auto symbol = receiveSymbol.toString();
            if (symbol.isEmpty())
                symbol = "empty";
            sendMessage("receive", { pd->generateSymbol(symbol) });
            object->updateIolets();
        }
    }

    void setPdBounds(Rectangle<int> const b) override
    {
        if (auto pic = ptr.get<t_fake_pic>()) {
            auto* patch = cnv->patch.getRawPointer();
            if (!patch)
                return;

            pd::Interface::moveObject(patch, pic.cast<t_gobj>(), b.getX(), b.getY());
        }
    }

    // [pic] takes its size from the image and doesn't save a custom one
    ResizeDirection getAllowedResizeDirections() const override
    {
        return ResizeDirection::None;
    }

    Rectangle<int> getPdBounds() override
    {
        if (auto pic = ptr.get<t_fake_pic>()) {
            auto* patch = cnv->patch.getRawPointer();
            if (!patch)
                return { };

            int x = 0, y = 0, w = 0, h = 0;
            pd::Interface::getObjectBounds(patch, pic.cast<t_gobj>(), &x, &y, &w, &h);
            return { x, y, w, h };
        }

        return { };
    }

    void updateSizeProperty() override
    {
        setPdBounds(object->getObjectBounds());
    }

    void openFile(String const& location)
    {
        if (location.isEmpty() || location == "empty")
            return;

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

        imageFile = findFile(location);

        auto const pathString = imageFile.getFullPathName();
        auto* rawPath = pathString.toRawUTF8();

        // A PNG's size is in its header, so it only gets decoded once, right before uploading it
        img = Image();
        int width, height;
        FileInputStream stream(imageFile);
        uint8 header[24];
        if (stream.openedOk() && stream.read(header, 24) == 24 && memcmp(header, "\x89PNG", 4) == 0 && memcmp(header + 12, "IHDR", 4) == 0) {
            width = static_cast<int>(ByteOrder::bigEndianInt(header + 16));
            height = static_cast<int>(ByteOrder::bigEndianInt(header + 20));
        } else {
            img = ImageFileFormat::loadFrom(imageFile).convertedToFormat(Image::ARGB);
            width = img.getWidth();
            height = img.getHeight();
        }
        imageNeedsReload = true;

        if (auto pic = ptr.get<t_fake_pic>()) {
            pic->x_filename = pd->generateSymbol(location);
            pic->x_fullname = pd->generateSymbol(rawPath);
            pic->x_width = width;
            pic->x_height = height;

            if (getValue<bool>(reportSize)) {
                StackArray<t_atom, 2> coordinates;
                SETFLOAT(&coordinates[0], width);
                SETFLOAT(&coordinates[1], height);
                outlet_list(pic->x_outlet, pd->generateSymbol("list"), 2, coordinates.data());
            }
        }

        object->updateBounds();
        repaint();
    }
};
