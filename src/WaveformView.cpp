#include "WaveformView.h"
#include "Theme.h"

WaveformView::WaveformView (UltraChopperProcessor& p)
    : processor (p),
      start (*p.parameters.getParameter (id::start), [this] (float v) { startValue = v; windowChanged(); }),
      length (*p.parameters.getParameter (id::length), [this] (float v) { lengthValue = v; windowChanged(); })
{
    setTooltip ("Drag the edges or the middle to choose what gets repeated. Wheel: zoom. Double click: zoom to window / whole sample.");
    sample = processor.getSample();
    start.sendInitialUpdate();
    length.sendInitialUpdate();
    showAll();
    timerCallback();
    startTimerHz (30);
}

void WaveformView::sampleChanged()
{
    sample = processor.getSample();
    active = findActivePart();
    showAll();
}

void WaveformView::showAll()
{
    setView (0.0, sample->getLength());
}

void WaveformView::showWindow()
{
    const auto window = getWindow();
    const auto margin = window.getLength() * 0.25;
    setView (window.getStart() - margin, window.getLength() + 2.0 * margin);
}

void WaveformView::setView (double newStart, double newLength)
{
    const auto total = (double) sample->getLength();
    viewLength = juce::jlimit (juce::jmin (16.0, total), total, newLength);
    viewStart = juce::jlimit (0.0, total - viewLength, newStart);
    waveformDirty = true;
    repaint();
}

void WaveformView::windowChanged()
{
    active = findActivePart();
    repaint();
}

void WaveformView::timerCallback()
{
    if (const auto current = processor.getEngine().getCurrentFrequency(); current > 0.0f)
        frequency = current;

    // Many things can change it: the note, the tempo, the mode...
    if (const auto now = findActivePart(); now != active)
    {
        active = now;
        repaint();
    }
}

//==============================================================================
juce::Range<double> WaveformView::getWindow() const
{
    const auto total = (double) sample->getLength();
    const auto from = juce::jlimit (0.0, juce::jmax (0.0, total - 2.0), startValue * total);
    const auto size = juce::jlimit (2.0, juce::jmax (2.0, total - from), lengthValue * 0.001 * sample->getSampleRate());
    return { from, from + size };
}

/** What is heard of the window before the next repetition cuts it. */
juce::Range<double> WaveformView::findActivePart() const
{
    const auto window = getWindow();
    const auto settings = processor.getSettings();
    const auto hz = settings.fixedFrequency ? settings.frequency : (double) frequency;

    if (settings.chopMode != uc::ChopMode::cut || hz <= 0.0)
        return window;

    const auto heard = juce::jmin (window.getLength(), sample->getSampleRate() * std::exp2 (settings.formant / 12.0) / hz);
    return settings.reverse ? window.withStart (window.getEnd() - heard)
                            : window.withLength (heard);
}

void WaveformView::setWindow (double newStart, double newLength)
{
    const auto total = (double) sample->getLength();
    start.setValueAsPartOfGesture ((float) (newStart / total));
    length.setValueAsPartOfGesture ((float) (newLength / sample->getSampleRate() * 1000.0));
}

WaveformView::Target WaveformView::findTarget (juce::Point<float> p) const
{
    if (getStrip().toFloat().contains (p))
        return Target::scroll;

    const auto window = getWindow();
    const auto toStart = std::abs (p.x - toX (window.getStart()));
    const auto toEnd = std::abs (p.x - toX (window.getEnd()));
    constexpr auto reach = 7.0f;

    if (juce::jmin (toStart, toEnd) <= reach)
    {
        // When both edges are on top of each other, take the one that can move towards the mouse.
        if (toStart < toEnd || (juce::exactlyEqual (toStart, toEnd) && p.x < toX (window.getStart())))
            return Target::startEdge;

        return Target::endEdge;
    }

    return Target::window;
}

void WaveformView::mouseMove (const juce::MouseEvent& e)
{
    switch (findTarget (e.position))
    {
        case Target::startEdge:
        case Target::endEdge:  setMouseCursor (juce::MouseCursor::LeftRightResizeCursor); break;
        case Target::window:   setMouseCursor (juce::MouseCursor::DraggingHandCursor); break;
        case Target::scroll:
        case Target::none:     setMouseCursor (juce::MouseCursor::NormalCursor); break;
    }
}

void WaveformView::mouseDown (const juce::MouseEvent& e)
{
    dragging = findTarget (e.position);
    windowAtMouseDown = getWindow();
    sampleAtMouseDown = toSample (e.position.x);

    if (dragging == Target::scroll)
    {
        const auto position = e.position.x / (float) getWidth() * sample->getLength();

        if (! juce::Range<double> (viewStart, viewStart + viewLength).contains (position))
            setView (position - viewLength * 0.5, viewLength);

        viewStartAtMouseDown = viewStart;
        return;
    }

    start.beginGesture();
    length.beginGesture();
}

void WaveformView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging == Target::none)
        return;

    const auto total = (double) sample->getLength();

    if (dragging == Target::scroll)
    {
        setView (viewStartAtMouseDown + e.getOffsetFromDragStart().x / (double) getWidth() * total, viewLength);
        return;
    }

    if (! e.mouseWasDraggedSinceMouseDown())
        return;

    const auto moved = toSample (e.position.x) - sampleAtMouseDown;
    const auto shortest = juce::jmax (2.0, sample->getSampleRate() * 0.0001);
    const auto from = windowAtMouseDown.getStart(), to = windowAtMouseDown.getEnd();

    if (dragging == Target::startEdge)
    {
        const auto newStart = juce::jlimit (0.0, juce::jmax (0.0, to - shortest), from + moved);
        setWindow (newStart, to - newStart);
    }
    else if (dragging == Target::endEdge)
    {
        setWindow (from, juce::jlimit (shortest, juce::jmax (shortest, total - from), to - from + moved));
    }
    else
    {
        // Clicking away from the window brings it to the mouse first.
        const auto grabbedInside = windowAtMouseDown.contains (sampleAtMouseDown);
        const auto origin = grabbedInside ? from : sampleAtMouseDown - (to - from) * 0.5;
        setWindow (juce::jlimit (0.0, juce::jmax (0.0, total - (to - from)), origin + moved), to - from);
    }
}

void WaveformView::mouseUp (const juce::MouseEvent&)
{
    if (dragging != Target::none && dragging != Target::scroll)
    {
        start.endGesture();
        length.endGesture();
    }

    dragging = Target::none;
}

void WaveformView::mouseDoubleClick (const juce::MouseEvent&)
{
    if (viewLength < sample->getLength())
        showAll();
    else
        showWindow();
}

void WaveformView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (std::abs (wheel.deltaX) > std::abs (wheel.deltaY))
    {
        setView (viewStart - wheel.deltaX * viewLength, viewLength);
        return;
    }

    const auto anchor = toSample (e.position.x);
    const auto newLength = juce::jlimit (juce::jmin (16.0, (double) sample->getLength()), (double) sample->getLength(),
                                         viewLength * std::exp2 (-2.0 * wheel.deltaY));
    setView (anchor - (anchor - viewStart) * newLength / viewLength, newLength);
}

//==============================================================================
juce::Path WaveformView::createWaveform (juce::Rectangle<float> area, double from, double size) const
{
    juce::Path path;
    const auto toY = [&area] (float v) { return area.getCentreY() - juce::jlimit (-1.0f, 1.0f, v) * area.getHeight() * 0.47f; };
    const auto columns = (int) area.getWidth();
    const auto perColumn = size / columns;

    if (perColumn < 2.0) // Zoomed in: a line through the interpolated samples.
    {
        for (int x = 0; x <= columns; ++x)
        {
            const auto value = sample->read (0, from + x * perColumn);
            const juce::Point<float> p { area.getX() + (float) x, toY (0.5f * (value[0] + value[1])) };
            x == 0 ? path.startNewSubPath (p) : path.lineTo (p);
        }

        juce::Path stroked;
        juce::PathStrokeType (1.6f).createStrokedPath (stroked, path);
        return stroked;
    }

    for (int x = 0; x < columns; ++x)
    {
        const auto peak = sample->getPeak (from + x * perColumn, from + (x + 1) * perColumn);
        const auto top = toY (peak.hi), bottom = toY (peak.lo);
        path.addRectangle (area.getX() + (float) x, top, 1.0f, juce::jmax (1.0f, bottom - top));
    }

    return path;
}

void WaveformView::paint (juce::Graphics& g)
{
    const auto area = getWaveArea().toFloat();
    const auto strip = getStrip().toFloat();

    if (waveformDirty)
    {
        waveform = createWaveform (area, viewStart, viewLength);
        overview = createWaveform (strip.reduced (0.0f, 2.0f), 0.0, sample->getLength());
        waveformDirty = false;
    }

    // The ivory behind it is part of the background picture.
    g.setColour (theme::softInk.withAlpha (0.16f));

    for (int i = 1; i < 8; ++i)
        g.drawVerticalLine (juce::roundToInt (area.getWidth() * (float) i / 8.0f), area.getY(), area.getBottom());

    g.setColour (theme::softInk.withAlpha (0.45f));
    g.drawHorizontalLine (juce::roundToInt (area.getCentreY()), area.getX(), area.getRight());

    const auto window = getWindow();
    const auto left = toX (window.getStart()), right = juce::jmax (left + 1.0f, toX (window.getEnd()));
    const auto selection = area.withX (left).withRight (right);
    const auto activeArea = area.withX (toX (active.getStart())).withRight (toX (active.getEnd())); // What is heard

    g.setColour (theme::orange.withAlpha (0.16f));
    g.fillRect (selection);
    g.setColour (theme::red.withAlpha (0.14f));
    g.fillRect (activeArea);

    g.setColour (juce::Colour (0xff6b5a4c));
    g.fillPath (waveform);

    const auto drawPart = [&] (juce::Rectangle<float> part, juce::Colour colour)
    {
        const juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (part.getSmallestIntegerContainer().getIntersection (getWaveArea()));
        g.setColour (colour);
        g.fillPath (waveform);
    };

    drawPart (selection, theme::orange);
    drawPart (activeArea, theme::red);

    for (const auto x : { left, right })
    {
        g.setColour (theme::ink);
        g.fillRect (x - 0.9f, area.getY(), 1.8f, area.getHeight());
        assets->plug.draw (g, juce::Rectangle<float> (30.0f, 52.5f).withPosition (x - 15.0f, area.getY() - 1.0f));
    }

    // The whole sample, with the visible part highlighted.
    const auto stripX = [&] (double position) { return (float) (position / sample->getLength()) * strip.getWidth(); };
    g.setColour (theme::softInk.withAlpha (0.30f));
    g.fillRect (strip);
    g.setColour (theme::ivory);
    g.fillRect (strip.withX (stripX (viewStart)).withRight (stripX (viewStart + viewLength)));
    g.setColour (theme::softInk);
    g.fillPath (overview);
    g.fillRect (strip.withHeight (1.0f));
    g.setColour (theme::red);
    g.fillRect (strip.withX (stripX (window.getStart()))
                     .withWidth (juce::jmax (2.0f, stripX (window.getLength()))).withTrimmedTop (strip.getHeight() - 3.0f));
}
