/*
 // Copyright (c) 2026 Timothy Schoen.
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */

#include "DetectiveMode.h"

#include <nanovg_async.h>

#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Canvas.h"
#include "CanvasViewport.h"
#include "Connection.h"
#include "LookAndFeel.h"
#include "Utility/Fonts.h"
#include "Utility/NVGGraphicsContext.h"

namespace {
// In screen pixels: the bubble keeps its size at any zoom
constexpr float bubblePaddingX = 8.0f;
constexpr float bubblePaddingY = 5.0f;
constexpr float bubbleFontHeight = 13.5f;
constexpr float bubbleMaxWidth = 280.0f;
constexpr float bubbleArrowSize = 5.0f;
constexpr float bubbleGap = 3.0f;
constexpr float dotRadius = 4.0f;
Rectangle<float> const dotArea(-8.0f, -8.0f, 16.0f, 16.0f);

constexpr int maxWordLength = 20;
constexpr int maxPreviewLength = 44;

// The message's text, broken between words, or inside a word that's too long for the bubble
TextLayout createBubbleLayout(String const& text, Colour const colour, int const wrapWidth)
{
    auto createLayout = [&](AttributedString::WordWrap const wordWrap) {
        AttributedString attributedText;
        attributedText.setJustification(Justification::topLeft);
        attributedText.setWordWrap(wordWrap);
        attributedText.append(text, Fonts::getDefaultFont().withHeight(bubbleFontHeight), colour);

        TextLayout layout;
        layout.createLayout(attributedText, static_cast<float>(wrapWidth));
        return layout;
    };

    auto layout = createLayout(AttributedString::byWord);
    if (layout.getWidth() > static_cast<float>(wrapWidth))
        layout = createLayout(AttributedString::byChar);

    return layout;
}

// The start of a message, and how many atoms were left out
String createPreview(t_symbol const* symbol, int const argc, t_atom const* argv)
{
    // Keeps both ends of a long word: file paths differ at the end
    auto shorten = [](String const& word) {
        if (word.length() <= maxWordLength)
            return word;
        return word.substring(0, maxWordLength / 2 - 1) + String(CharPointer_UTF8("\xe2\x80\xa6")) + word.getLastCharacters(maxWordLength / 2);
    };

    auto text = shorten(String::fromUTF8(symbol->s_name));
    for (int i = 0; i < argc; i++) {
        auto const word = shorten(pd::Atom(argv + i).toString());
        if (text.length() + word.length() >= maxPreviewLength)
            return text + " (+" + String(argc - i) + ")";
        text << ' ' << word;
    }
    return text;
}

// The canvas that shows a connection, or nullptr if the connection is out of view
Canvas* getCanvasInView(Connection const* connection)
{
    if (!connection || !connection->isShowing())
        return nullptr;
    auto* cnv = connection->findParentComponentOfClass<Canvas>();
    if (!cnv || !cnv->viewport || cnv->isGraph || getValue<bool>(cnv->presentationMode))
        return nullptr;
    return cnv->viewport->getViewArea().intersects(connection->getBounds().toFloat()) ? cnv : nullptr;
}
}

DetectiveMode::DetectiveMode(PluginProcessor* processor)
    : pd(processor)
{
    speed.referTo(SettingsFile::getInstance()->getPropertyAsValue("detective_speed"));
}

DetectiveMode::~DetectiveMode()
{
    setEnabled(false);
}

void DetectiveMode::setEnabled(bool const shouldBeEnabled)
{
    if (shouldBeEnabled == enabled)
        return;

    enabled = shouldBeEnabled;
    if (enabled) {
        // Dispatch what Pd sent before now, so we don't receive it
        pd->flushMessageQueue();
        pd->messageDispatcher->setRawMessageListener(this);
    } else {
        pd->messageDispatcher->setRawMessageListener(nullptr);
        stopTimer();
        stopMessage();
        pending.clear();
        pendingMs = 0.0f;
        paused = false;
        stepping = false;
    }
}

void DetectiveMode::step()
{
    if (bubbles.empty())
        return;

    // The previous step is still playing: go straight to the next message
    if (stepping)
        startNextMessage();

    paused = true;
    stepping = !bubbles.empty();
}

void DetectiveMode::receiveRawMessage(t_symbol* symbol, int const argc, t_atom const* argv, SmallArray<juce::WeakReference<pd::MessageListener>> const& listeners)
{
    Message message;
    for (auto const& listener : listeners) {
        if (auto* connection = dynamic_cast<Connection*>(listener.get()); getCanvasInView(connection))
            message.connections.add(connection);
    }
    if (message.connections.empty())
        return;

    message.text = createPreview(symbol, argc, argv);
    message.durationMs = jlimit(minDurationMs, maxDurationMs, message.connections[0]->getPath().getLength() * durationPerPixelMs);
    pendingMs += message.durationMs;
    pending.emplace_back(std::move(message));

    // Stop listening until these have played
    if (pendingMs >= maxPendingMs)
        pd->messageDispatcher->setRawMessageListener(nullptr);

    if (!isTimerRunning()) {
        lastTickMs = Time::getMillisecondCounterHiRes();
        startTimerHz(60);
    }
}

void DetectiveMode::startNextMessage()
{
    stopMessage();

    while (bubbles.empty() && !pending.empty()) {
        current = std::move(pending.front());
        pending.remove_at(0);
        pendingMs -= current.durationMs;

        for (auto const& connection : current.connections) {
            if (auto* cnv = getCanvasInView(connection)) {
                Bubble bubble;
                bubble.canvas = cnv;
                bubble.connection = connection;
                bubbles.add(std::move(bubble));
            }
        }

        if (!showMessage())
            stopMessage();
    }

    if (pending.empty()) {
        pendingMs = 0.0f;
        pd->messageDispatcher->setRawMessageListener(this);
    }
}

void DetectiveMode::stopMessage()
{
    for (auto const& bubble : bubbles) {
        if (auto* cnv = bubble.canvas.getComponent())
            cnv->repaint(bubble.area);
    }

    bubbles.clear();
    progress = 0.0f;
}

// Skips the parts of the cable that are out of view. Returns false if there's nothing left to show
bool DetectiveMode::showMessage()
{
    for (; progress < 1.0f; progress += 1.0f / 64.0f) {
        bool visible = false;
        for (auto& bubble : bubbles)
            visible |= updateBubble(bubble);
        if (visible)
            return true;
    }
    return false;
}

void DetectiveMode::timerCallback()
{
    // After a stall, carry on from where the message was instead of jumping ahead
    auto const now = Time::getMillisecondCounterHiRes();
    auto const elapsedMs = jmin(static_cast<float>(now - lastTickMs), 50.0f);
    lastTickMs = now;

    if (!isPaused())
        stepping = false;

    if (isPaused() && !stepping) {
        // A paused message stays where it is, also while its tab is hidden
        bool exists = false;
        for (auto& bubble : bubbles) {
            updateBubble(bubble);
            exists |= bubble.connection != nullptr;
        }
        if (!exists)
            startNextMessage();
    } else {
        progress += elapsedMs * jlimit(0.1f, 5.0f, getValue<float>(speed)) / current.durationMs;
        if (!showMessage()) {
            stepping = false;
            startNextMessage();
        }
    }

    // Nothing left to show: the next message starts the timer again
    if (bubbles.empty())
        stopTimer();
}

// Returns false if the dot is out of view
bool DetectiveMode::updateBubble(Bubble& bubble) const
{
    auto const* connection = bubble.connection.getComponent();
    auto* cnv = getCanvasInView(connection);
    if (cnv) {
        auto getObjectArea = [](Object const* object) {
            return object ? object->getBounds().reduced(Object::margin).toFloat() : Rectangle<float>();
        };
        auto const& path = connection->getPath();
        auto const visibleArea = cnv->viewport->getViewArea();
        auto const sender = getObjectArea(connection->outobj);
        auto const receiver = getObjectArea(connection->inobj);
        auto const textColour = getThemeColours(*cnv).popupMenuTextColour;

        if (bubble.progress == progress && bubble.path == path && bubble.visibleArea == visibleArea && bubble.sender == sender && bubble.receiver == receiver && bubble.textColour == textColour)
            return !bubble.area.isEmpty();

        bubble.dot = path.getPointAlongPath(progress * path.getLength());
        bubble.scale = 1.0f / getValue<float>(cnv->zoomScale);

        // Wrap the text so the widest bubble still fits in the view
        auto const maxBubbleWidth = jlimit(60.0f, bubbleMaxWidth, visibleArea.getWidth() / bubble.scale - 16.0f);
        if (bubble.visibleArea.getWidth() != visibleArea.getWidth() || bubble.textColour != textColour)
            bubble.layout = createBubbleLayout(current.text, textColour, static_cast<int>(maxBubbleWidth - 2.0f * bubblePaddingX));

        bubble.progress = progress;
        bubble.path = path;
        bubble.visibleArea = visibleArea;
        bubble.sender = sender;
        bubble.receiver = receiver;
        bubble.textColour = textColour;
    }

    auto const previousArea = bubble.area;
    bubble.area = {};
    if (!cnv) {
        bubble.progress = -1.0f;
    } else if (bubble.visibleArea.contains(bubble.dot)) {
        placeBubble(bubble);
        bubble.area = (bubble.box.getUnion(dotArea).expanded(3.0f) * bubble.scale + bubble.dot).getSmallestIntegerContainer();
    }

    if (bubble.canvas)
        bubble.canvas->repaint(previousArea.getUnion(bubble.area));
    return !bubble.area.isEmpty();
}

// Puts the box close to the dot, where it covers as little as possible of the objects that send and receive the message
void DetectiveMode::placeBubble(Bubble& bubble)
{
    auto toScreen = [&bubble](Rectangle<float> const& area) { return (area - bubble.dot) / bubble.scale; };
    auto const view = toScreen(bubble.visibleArea).reduced(4.0f);
    auto const sender = toScreen(bubble.sender).expanded(bubbleGap);
    auto const receiver = toScreen(bubble.receiver).expanded(bubbleGap);

    auto const width = std::ceil(bubble.layout.getWidth()) + 2.0f * bubblePaddingX;
    auto const height = std::ceil(bubble.layout.getHeight()) + 2.0f * bubblePaddingY;
    constexpr auto offset = dotRadius + bubbleGap + bubbleArrowSize;

    auto const previous = bubble.box;
    auto lowestCost = std::numeric_limits<float>::max();
    for (auto const x : { offset, -offset - width, width * -0.5f, sender.getRight(), sender.getX() - width, receiver.getRight(), receiver.getX() - width, previous.getX() }) {
        for (auto const y : { height * -0.5f, offset, -offset - height, sender.getBottom(), sender.getY() - height, receiver.getBottom(), receiver.getY() - height, previous.getY() }) {
            auto const box = Rectangle<float>(x, y, width, height).constrainedWithin(view);
            auto cost = std::abs(box.getConstrainedPoint({}).x) * 0.5f + std::abs(box.getCentreY());
            for (auto const& obstacle : { sender, receiver, dotArea }) {
                auto const covered = box.getIntersection(obstacle);
                cost += covered.getWidth() * covered.getHeight() * 10.0f;
            }
            // Moving along with the dot looks calmer than jumping around it
            if (!previous.isEmpty())
                cost += box.getCentre().getDistanceFrom(previous.getCentre()) * 0.5f;

            if (cost < lowestCost) {
                lowestCost = cost;
                bubble.box = box;
            }
        }
    }
}

void DetectiveMode::render(Canvas const* cnv, NVGcontext* nvg, Rectangle<int> const invalidRegion) const
{
    for (auto const& bubble : bubbles) {
        if (bubble.canvas.getComponent() != cnv || bubble.area.isEmpty() || !bubble.area.intersects(invalidRegion))
            continue;

        // Draw in screen pixels, from the dot
        auto const& colours = getThemeColours(*cnv);
        NVGScopedState scopedState(nvg);
        nanovg::nvgTranslate(nvg, bubble.dot.x, bubble.dot.y);
        nanovg::nvgScale(nvg, bubble.scale, bubble.scale);

        // A dot on the cable: a halo, and a ring that sets it apart from a cable of the same colour
        auto const drawDot = [nvg](float const radius, Colour const colour) {
            nanovg::nvgBeginPath(nvg);
            nanovg::nvgFillColor(nvg, nvgColour(colour));
            nanovg::nvgCircle(nvg, 0.0f, 0.0f, radius);
            nanovg::nvgFill(nvg);
        };
        drawDot(dotArea.getWidth() * 0.5f, colours.dataColour.withAlpha(0.25f));
        drawDot(dotRadius + 1.5f, colours.canvasBackgroundColour);
        drawDot(dotRadius, colours.dataColour);

        // Looks like a tooltip, with an arrow that points at the dot
        constexpr auto cornerRadius = Corners::defaultCornerRadius;
        auto const& box = bubble.box;
        auto const nearest = box.getConstrainedPoint({});
        auto const beside = std::abs(nearest.x) > std::abs(nearest.y);
        auto const base = box.reduced(beside ? 1.0f : cornerRadius + bubbleArrowSize, beside ? cornerRadius + bubbleArrowSize : 1.0f).getConstrainedPoint({});
        auto const along = beside ? Point<float>(0.0f, 1.0f) : Point<float>(1.0f, 0.0f);
        auto const distance = base.getDistanceFromOrigin();
        auto const direction = distance > 0.0f ? base / distance : Point<float>();
        auto const tip = direction * jmin(distance, jmax(dotRadius + bubbleGap, distance - 2.0f * bubbleArrowSize));

        auto const drawShape = [&](float const outline, Colour const colour) {
            auto const outer = box.expanded(outline);
            auto const left = base - along * (bubbleArrowSize + outline);
            auto const right = base + along * (bubbleArrowSize + outline);
            auto const point = tip - direction * outline * 1.4f;
            nanovg::nvgBeginPath(nvg);
            nanovg::nvgRoundedRect(nvg, outer.getX(), outer.getY(), outer.getWidth(), outer.getHeight(), cornerRadius + outline);
            nanovg::nvgMoveTo(nvg, left.x, left.y);
            nanovg::nvgLineTo(nvg, point.x, point.y);
            nanovg::nvgLineTo(nvg, right.x, right.y);
            nanovg::nvgClosePath(nvg);
            nanovg::nvgFillColor(nvg, nvgColour(colour));
            nanovg::nvgFill(nvg);
        };
        drawShape(1.0f, colours.outlineColour);
        drawShape(0.0f, colours.popupMenuBackgroundColour);

        // Text at negative coordinates gets culled
        nanovg::nvgTranslate(nvg, box.getX(), box.getY());
        auto const textBounds = box.withZeroOrigin().reduced(bubblePaddingX, bubblePaddingY);
        if (auto* llgc = cnv->editor->getNanoLLGC(); llgc && !textBounds.isEmpty()) {
            Graphics g(*llgc);
            NVGGraphicsContext::ScopedAnchoredDraw anchor(*llgc, textBounds);
            bubble.layout.draw(g, textBounds);
        }
    }
}
