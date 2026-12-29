/*
 // Copyright (c) 2024 Alexander Mitchell
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */

#pragma once

#include "Canvas.h"
#include "Object.h"

class CanvasSearchHighlight final : public Component {
    SafePointer<Object> targetObj;
    Canvas* parentCnv;
    float opacity = 2.0f;

public:
    CanvasSearchHighlight(Canvas* cnv, Object* obj)
        : targetObj(obj)
        , parentCnv(cnv)
    {
        setInterceptsMouseClicks(false, false);

        cnv->addAndMakeVisible(this);
        setBounds(targetObj->getBounds());
        updater.addAnimator(fade);
    }

    void render(VZGraphics& g)
    {
        if (!targetObj) {
            parentCnv->removeCanvasSearchHighlight();
            return;
        }

        auto const colour = getThemeColours(*this).objectSelectedOutlineColour.withAlpha(jmin(opacity, 1.0f));
        g.fillRoundedRectangle(targetObj->getBounds().reduced(Object::margin).toFloat(), getPlugDataLook(*this).getObjectCornerRadius(), colour.withMultipliedAlpha(0.59f), colour);
    }

    void chainAnimation(Animator const& previousAnimation)
    {
        updater.addAnimator(previousAnimation, [this]() {
            fade.start();
        });
        previousAnimation.start();
    }

    VBlankAnimatorUpdater updater { this };
    Animator fade = ValueAnimatorBuilder { }
                        .withDurationMs(270)
                        .withEasing(Easings::createEaseOut())
                        .withValueChangedCallback([this](float v) {
                            opacity = 1.0f - v;
                            repaint();
                        })
                        .build();
};
