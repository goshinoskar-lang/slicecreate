#include "PluginEditor.h"
#include "BinaryData.h"

// ============================================================================ retro helpers
juce::Colour Retro::slice (int i)
{
    // Desaturated tags so they sit nicely on the taupe/black palette
    static const juce::uint32 cols[] = { 0xffd9775a, 0xff6fa8c7, 0xff9cc46b, 0xffa985c2,
                                         0xff5fbcb4, 0xffe0b25a, 0xffd17496, 0xffc2c46b };
    return juce::Colour (cols[i % 8]).withMultipliedBrightness (i >= 8 ? 0.82f : 1.0f);
}

namespace
{
// Shared between editor instances and released with the last one, never at DLL unload
// (a static Typeface that outlives JUCE can crash the host on exit).
struct PixelFonts
{
    PixelFonts()
    {
        int size = 0;
        if (auto* d = SliceCrateData::getNamedResource ("SilkscreenRegular_ttf", size))
            regular = juce::Typeface::createSystemTypefaceFor (d, (size_t) size);
        if (auto* d = SliceCrateData::getNamedResource ("SilkscreenBold_ttf", size))
            heavy = juce::Typeface::createSystemTypefaceFor (d, (size_t) size);
    }
    juce::Typeface::Ptr regular, heavy;
};
} // namespace

juce::Font Retro::font (float height, bool bold)
{
    juce::SharedResourcePointer<PixelFonts> fonts;
    auto regular = fonts->regular, heavy = fonts->heavy;
    auto tf = bold && heavy != nullptr ? heavy : regular;
    if (tf == nullptr)
        return juce::Font (juce::FontOptions (height, juce::Font::bold));
    return juce::Font (juce::FontOptions (tf).withHeight (height));
}

void Retro::bevel (juce::Graphics& g, juce::Rectangle<float> r, bool raised, juce::Colour fill)
{
    g.setColour (fill);
    g.fillRect (r);
    const float t = 2.0f;
    auto hi = raised ? light : shadow, lo = raised ? shadow : light;
    g.setColour (hi);
    g.fillRect (r.getX(), r.getY(), r.getWidth(), t);
    g.fillRect (r.getX(), r.getY(), t, r.getHeight());
    g.setColour (lo);
    g.fillRect (r.getX(), r.getBottom() - t, r.getWidth(), t);
    g.fillRect (r.getRight() - t, r.getY(), t, r.getHeight());
}

void Retro::embossed (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r, juce::Justification j, float height)
{
    g.setFont (font (height));
    g.setColour (ink);
    g.drawText (text, r.translated (2.0f, 2.0f), j, false);
    g.setColour (cream);
    g.drawText (text, r, j, false);
}

RetroLookAndFeel::RetroLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, Retro::frame);
    setColour (juce::TextButton::buttonColourId, Retro::panel);
    setColour (juce::TextButton::buttonOnColourId, Retro::panelDark);
    setColour (juce::TextButton::textColourOffId, Retro::ink);
    setColour (juce::TextButton::textColourOnId, Retro::ink);
    setColour (juce::PopupMenu::backgroundColourId, Retro::panel);
    setColour (juce::PopupMenu::textColourId, Retro::ink);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, Retro::ink);
    setColour (juce::PopupMenu::highlightedTextColourId, Retro::wave);
}

void RetroLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& c, bool over, bool down)
{
    const bool sunk = down || b.getToggleState();
    auto fill = sunk ? Retro::panelDark : c;
    if (over && ! sunk)
        fill = fill.brighter (0.06f);
    Retro::bevel (g, b.getLocalBounds().toFloat(), ! sunk, fill);
}

void RetroLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool down)
{
    auto r = b.getLocalBounds().toFloat();
    if (down || b.getToggleState())
        r = r.translated (1.0f, 1.0f);
    const float h = juce::jmin (16.0f, (float) b.getHeight() * 0.5f);
    if (b.getProperties()["dark"])
    {
        g.setFont (Retro::font (h));
        g.setColour (b.getToggleState() ? Retro::ink : Retro::ink.withAlpha (0.45f));
        g.drawText (b.getButtonText(), r, juce::Justification::centred, false);
    }
    else
        Retro::embossed (g, b.getButtonText(), r, juce::Justification::centred, h);
}

void RetroLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool)
{
    auto r = b.getLocalBounds().toFloat();
    Retro::bevel (g, r, true, over ? Retro::panel.brighter (0.05f) : Retro::panel);
    auto led = r.removeFromLeft (r.getHeight()).reduced (r.getHeight() * 0.3f);
    g.setColour (b.getToggleState() ? Retro::led : Retro::ledOff);
    g.fillRect (led);
    g.setColour (Retro::ink);
    g.drawRect (led, 1.0f);
    Retro::embossed (g, b.getButtonText(), r.withTrimmedRight (r.getHeight() * 0.5f), juce::Justification::centred, 16.0f);
}

// ============================================================================ stepper
Stepper::Stepper (juce::String labelText, std::function<juce::String()> textFn, std::function<void (int)> onStep)
    : label (std::move (labelText)), getText (std::move (textFn)), step (std::move (onStep))
{
    addAndMakeVisible (up);
    addAndMakeVisible (down);
    up.onClick = [this] { step (1); repaint(); };
    down.onClick = [this] { step (-1); repaint(); };
    up.setRepeatSpeed (400, 80);
    down.setRepeatSpeed (400, 80);
}

void Stepper::resized()
{
    auto r = getLocalBounds();
    down.setBounds (r.removeFromRight (r.getHeight() + 6));
    up.setBounds (r.removeFromRight (r.getHeight() + 6));
}

void Stepper::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    r.removeFromRight ((float) (2 * (getHeight() + 6)));
    auto labelBox = r.removeFromLeft ((float) labelWidth);
    Retro::bevel (g, labelBox, true);
    Retro::embossed (g, label, labelBox.reduced (10.0f, 0.0f), juce::Justification::centredRight, 20.0f);
    Retro::bevel (g, r, true);
    g.setFont (Retro::font (16.0f, false));
    g.setColour (Retro::ink);
    g.drawText (getText(), r.reduced (8.0f, 0.0f), juce::Justification::centred, true);
}

void Stepper::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    if (std::abs (w.deltaY) > 0.0f)
    {
        step (w.deltaY > 0 ? 1 : -1);
        repaint();
    }
}

// ============================================================================ waveform
float WaveformView::xFor (juce::int64 s, juce::int64 total) const
{
    auto a = waveArea();
    return a.getX() + a.getWidth() * (float) ((double) s / (double) juce::jmax ((juce::int64) 1, total));
}

juce::int64 WaveformView::sampleFor (float x, juce::int64 total) const
{
    auto a = waveArea();
    return (juce::int64) ((double) (x - a.getX()) / a.getWidth() * (double) total);
}

juce::int64 WaveformView::snap (juce::int64 pos, bool shift) const
{
    // Snap to 1/4 beats, except in transient mode. Shift flips it.
    bool doSnap = proc.getChopMode() != ChopMode::Transients;
    if (shift)
        doSnap = ! doSnap;
    if (! doSnap)
        return pos;
    auto ctx = proc.getChopContext();
    auto grid = ctx.samplesPerBeat() / 4.0;
    return ctx.firstBeat + (juce::int64) (std::round ((double) (pos - ctx.firstBeat) / grid) * grid);
}

WaveformView::DragMode WaveformView::hitTestSelected (float x) const
{
    auto s = proc.getSample();
    if (s == nullptr)
        return DragMode::none;
    auto total = (juce::int64) s->audio.getNumSamples();
    auto region = proc.getPad (selectedPad);
    if (region.length() <= 0)
        return DragMode::none;
    auto x0 = xFor (region.start, total), x1 = xFor (region.end, total);
    if (std::abs (x - x0) < 6.0f)
        return DragMode::startEdge;
    if (std::abs (x - x1) < 6.0f)
        return DragMode::endEdge;
    if (x > x0 && x < x1)
        return DragMode::move;
    return DragMode::none;
}

juce::int64 WaveformView::stateKey() const
{
    auto s = proc.getSample();
    juce::int64 k = (juce::int64) (juce::pointer_sized_int) s.get();
    k = k * 31 + selectedPad;
    k = k * 31 + getWidth() * 7919 + getHeight();
    k = k * 31 + proc.getNumActivePads();
    k = k * 31 + (proc.isLoading() ? 1 : 0);
    for (int p = 0; p < proc.getNumActivePads(); ++p)
    {
        auto r = proc.getPad (p);
        k = k * 1000003 + r.start;
        k = k * 1000003 + r.end;
    }
    return k;
}

void WaveformView::paint (juce::Graphics& g)
{
    const float scale = juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto key = stateKey() * 31 + (juce::int64) (scale * 100.0f);
    if (key != cacheKey || ! cache.isValid())
    {
        cache = juce::Image (juce::Image::RGB, juce::roundToInt ((float) getWidth() * scale), juce::roundToInt ((float) getHeight() * scale), true);
        juce::Graphics cg (cache);
        cg.addTransform (juce::AffineTransform::scale (scale));
        renderBackground (cg, getLocalBounds().toFloat());
        cacheKey = key;
    }
    g.drawImage (cache, getLocalBounds().toFloat());

    // Live layer: playheads only
    auto s = proc.getSample();
    if (s == nullptr)
        return;
    const auto total = (juce::int64) s->audio.getNumSamples();
    auto a = waveArea();
    g.setColour (Retro::cream);
    for (int p = 0; p < proc.getNumActivePads(); ++p)
    {
        auto head = proc.getPadPlayhead (p);
        if (head >= 0.0f)
            g.fillRect (xFor ((juce::int64) head, total) - 1.0f, a.getY(), 2.0f, a.getHeight());
    }
}

void WaveformView::renderBackground (juce::Graphics& g, juce::Rectangle<float> bounds)
{
    Retro::bevel (g, bounds, false, Retro::panel);
    g.setColour (Retro::scopeBg);
    g.fillRect (bounds.reduced (4.0f));

    auto s = proc.getSample();
    auto a = waveArea();
    if (s == nullptr)
    {
        g.setColour (Retro::wave);
        g.setFont (Retro::font (16.0f));
        g.drawText (proc.isLoading() ? "DIGGING..." : "NO RECORD LOADED", a, juce::Justification::centred);
        return;
    }
    const auto total = (juce::int64) s->audio.getNumSamples();
    auto ctx = proc.getChopContext();

    // Bar lines only, very faint, like a scope graticule
    const double bar = ctx.samplesPerBeat() * 4.0;
    g.setColour (Retro::waveDim.withAlpha (0.45f));
    for (double pos = (double) ctx.firstBeat; pos < (double) total; pos += bar)
        g.drawVerticalLine ((int) xFor ((juce::int64) pos, total), a.getY(), a.getBottom());
    g.drawHorizontalLine ((int) a.getCentreY(), a.getX(), a.getRight());

    auto sel = proc.getPad (selectedPad);
    if (sel.length() > 0)
    {
        g.setColour (Retro::wave.withAlpha (0.12f));
        g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xFor (sel.start, total), a.getY(), xFor (sel.end, total), a.getBottom()));
    }

    // Waveform: solid green, dimmer outside the selected slice
    const int w = (int) a.getWidth();
    const float mid = a.getCentreY(), halfH = a.getHeight() * 0.48f;
    for (int px = 0; px < w; ++px)
    {
        auto b0 = px * SampleData::numPeakBins / w;
        auto b1 = juce::jmax (b0 + 1, (px + 1) * SampleData::numPeakBins / w);
        float m = 0.0f;
        for (int b = b0; b < b1 && b < s->peaks.size(); ++b)
            m = juce::jmax (m, s->peaks[b]);
        auto smp = sampleFor (a.getX() + (float) px, total);
        const bool inSel = sel.length() > 0 && smp >= sel.start && smp < sel.end;
        g.setColour (inSel || sel.length() <= 0 ? Retro::wave : Retro::wave.withAlpha (0.55f));
        g.fillRect (a.getX() + (float) px, mid - m * halfH, 1.0f, juce::jmax (1.0f, 2.0f * m * halfH));
    }

    if (sel.length() > 0)
        for (auto x : { xFor (sel.start, total), xFor (sel.end, total) })
        {
            g.setColour (Retro::cream);
            g.fillRect (x - 1.0f, a.getY(), 2.0f, a.getHeight());
            g.fillRect (x - 4.0f, a.getCentreY() - 8.0f, 8.0f, 16.0f);
        }

    // Numbered flags (nudged right where they'd overlap)
    std::vector<float> taken;
    for (int p = 0; p < proc.getNumActivePads(); ++p)
    {
        auto r = proc.getPad (p);
        if (r.length() <= 0)
            continue;
        auto x = xFor (r.start, total);
        // Bounded on purpose: comparing against the exact float step (x = t + 19, then
        // |t - x| < 19) can stay true through rounding and spin forever. That infinite loop
        // was the "freeze then quit" bug when two slices started at the same spot.
        for (size_t pass = 0; pass <= taken.size(); ++pass)
        {
            bool moved = false;
            for (auto t : taken)
                if (std::abs (t - x) < 18.0f)
                {
                    x = t + 19.0f;
                    moved = true;
                }
            if (! moved)
                break;
        }
        taken.push_back (x);
        juce::Rectangle<float> flag (x - 1.0f, 6.0f, 18.0f, 16.0f);
        g.setColour (p == selectedPad ? Retro::cream : Retro::slice (p));
        g.fillRect (flag);
        g.setColour (Retro::frame);
        g.setFont (Retro::font (12.0f));
        g.drawText (juce::String (p + 1), flag, juce::Justification::centred);
    }

    g.setColour (Retro::waveDim.brighter (0.6f));
    g.setFont (Retro::font (12.0f, false));
    g.drawText (juce::String (total / s->sampleRate, 1) + " S" + (s->hasStems() ? "   STEMS" : ""),
                bounds.reduced (14.0f, 8.0f).removeFromTop (14.0f), juce::Justification::topRight);
}

void WaveformView::mouseMove (const juce::MouseEvent& e)
{
    auto m = hitTestSelected ((float) e.x);
    setMouseCursor (m == DragMode::startEdge || m == DragMode::endEdge ? juce::MouseCursor::LeftRightResizeCursor
                    : m == DragMode::move                              ? juce::MouseCursor::DraggingHandCursor
                                                                       : juce::MouseCursor::NormalCursor);
}

void WaveformView::mouseDown (const juce::MouseEvent& e)
{
    auto s = proc.getSample();
    if (s == nullptr)
        return;
    auto total = (juce::int64) s->audio.getNumSamples();

    if (e.y < 24)
    {
        for (int p = proc.getNumActivePads(); --p >= 0;)
        {
            auto x = xFor (proc.getPad (p).start, total);
            if (e.x >= x - 2 && e.x <= x + 19)
            {
                if (onSelectPad)
                    onSelectPad (p);
                return;
            }
        }
    }

    dragMode = hitTestSelected ((float) e.x);
    if (dragMode == DragMode::none)
    {
        auto pos = sampleFor ((float) e.x, total);
        int best = -1;
        for (int p = 0; p < proc.getNumActivePads(); ++p)
        {
            auto r = proc.getPad (p);
            if (pos >= r.start && pos < r.end && (best < 0 || r.length() < proc.getPad (best).length()))
                best = p;
        }
        if (best >= 0 && onSelectPad)
            onSelectPad (best);
        dragMode = hitTestSelected ((float) e.x);
    }
    dragOrigin = proc.getPad (selectedPad);
}

void WaveformView::mouseDrag (const juce::MouseEvent& e)
{
    auto s = proc.getSample();
    if (s == nullptr || dragMode == DragMode::none)
        return;
    auto total = (juce::int64) s->audio.getNumSamples();
    auto delta = sampleFor ((float) e.x, total) - sampleFor ((float) e.getMouseDownX(), total);
    auto r = dragOrigin;
    const bool shift = e.mods.isShiftDown();
    if (dragMode == DragMode::move)
    {
        r.start = snap (dragOrigin.start + delta, shift);
        r.end = r.start + dragOrigin.length();
        if (r.end > total)
        {
            r.end = total;
            r.start = total - dragOrigin.length();
        }
    }
    else if (dragMode == DragMode::startEdge)
        r.start = juce::jmin (snap (dragOrigin.start + delta, shift), r.end - 1);
    else
        r.end = juce::jmax (snap (dragOrigin.end + delta, shift), r.start + 1);
    proc.setPad (selectedPad, r);
}

void WaveformView::mouseUp (const juce::MouseEvent&)
{
    dragMode = DragMode::none;
}

// ============================================================================ pads
void PadButton::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (2.0f);
    const bool active = index < proc.getNumActivePads() && proc.getPad (index).length() > 0;
    const float head = proc.getPadPlayhead (index);
    const bool playing = head >= 0.0f;

    Retro::bevel (g, r, ! (playing || pressed), playing ? Retro::panelDark : Retro::panel);
    auto inner = r.reduced (5.0f);
    auto top = inner.removeFromTop (18.0f);

    // Number tag + MIDI note
    auto tag = top.removeFromLeft (22.0f);
    g.setColour (active ? Retro::slice (index) : Retro::ledOff);
    g.fillRect (tag);
    g.setColour (Retro::frame);
    g.setFont (Retro::font (12.0f));
    g.drawText (juce::String (index + 1), tag, juce::Justification::centred);
    g.setColour (Retro::ink);
    g.setFont (Retro::font (12.0f, false));
    g.drawText (juce::MidiMessage::getMidiNoteName (SliceCrateProcessor::baseNoteFor (proc.getEditDeck()) + index, true, true, 3),
                top, juce::Justification::centredRight);
    if (active && proc.getEditDeck() == SliceCrateProcessor::drumDeck && index == proc.getLinkPad())
    {
        g.setColour (Retro::led.darker (0.3f));
        g.drawText ("LINK", top.withTrimmedLeft (4.0f), juce::Justification::centredLeft);
        g.setColour (Retro::ink);
    }

    // Little black scope with the slice
    auto scope = inner.withTrimmedTop (4.0f).withTrimmedBottom (16.0f);
    g.setColour (Retro::scopeBg);
    g.fillRect (scope);
    auto s = proc.getSample();
    auto slice = proc.getPad (index);
    if (active && s != nullptr)
    {
        auto wave = scope.reduced (3.0f, 3.0f);
        const int w = juce::jmax (1, (int) wave.getWidth());
        if (cachedSample != s.get() || cachedSlice.start != slice.start || cachedSlice.end != slice.end || cachedWidth != w)
        {
            // Scan the slice once (subsampled for long slices) and normalise
            mags.assign ((size_t) w, 0.0f);
            const float* d = s->audio.getReadPointer (0);
            const auto len = (juce::int64) s->audio.getNumSamples();
            float peak = 0.001f;
            for (int px = 0; px < w; ++px)
            {
                auto a0 = juce::jmin (len, slice.start + slice.length() * px / w);
                auto b0 = juce::jmin (len, juce::jmax (a0 + 1, slice.start + slice.length() * (px + 1) / w));
                const auto stride = juce::jmax ((juce::int64) 1, (b0 - a0) / 256);
                float m = 0.0f;
                for (auto i = a0; i < b0; i += stride)
                    m = juce::jmax (m, std::abs (d[i]));
                mags[(size_t) px] = m;
                peak = juce::jmax (peak, m);
            }
            for (auto& m : mags)
                m /= peak;
            cachedSample = s.get();
            cachedSlice = slice;
            cachedWidth = w;
        }
        const float mx = 1.0f;
        const float mid = wave.getCentreY(), halfH = wave.getHeight() * 0.5f;
        for (int px = 0; px < w; ++px)
        {
            const bool past = playing && (double) slice.start + (double) slice.length() * px / w < (double) head;
            const float m = mags[(size_t) px] / mx;
            g.setColour (past ? Retro::cream : Retro::wave);
            g.fillRect (wave.getX() + (float) px, mid - m * halfH, 1.0f, juce::jmax (1.0f, 2.0f * m * halfH));
        }
        g.setColour (Retro::ink);
        g.setFont (Retro::font (12.0f, false));
        g.drawText (Chopper::describeLength (slice, proc.getChopContext()).toUpperCase(), inner.removeFromBottom (14.0f),
                    juce::Justification::centredLeft);
    }

    if (selected)
    {
        g.setColour (Retro::cream);
        g.drawRect (getLocalBounds().toFloat(), 2.0f);
    }
}

void PadButton::mouseDown (const juce::MouseEvent&)
{
    if (onSelect)
        onSelect (index);
    pressed = true;
    dragging = false;
    proc.playPadFromUI (index, true);
    repaint();
}

void PadButton::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging || e.getDistanceFromDragStart() < 8)
        return;
    dragging = true;
    if (pressed)
    {
        proc.playPadFromUI (index, false);
        pressed = false;
    }
    // Render the slice to a WAV and hand it to the OS as a file drag (drops straight into Ableton)
    auto file = proc.exportPad (index);
    if (file.existsAsFile())
        juce::DragAndDropContainer::performExternalDragDropOfFiles ({ file.getFullPathName() }, false, this);
}

void PadButton::mouseUp (const juce::MouseEvent&)
{
    if (pressed)
        proc.playPadFromUI (index, false);
    pressed = false;
    dragging = false;
    repaint();
}

// ============================================================================ editor
SliceCrateEditor::SliceCrateEditor (SliceCrateProcessor& p)
    : AudioProcessorEditor (p), proc (p), waveform (p)
{
    setLookAndFeel (&lnf);

    auto paramText = [this] (const char* id)
    {
        return [this, id]
        {
            auto* prm = proc.params.getParameter (id);
            return (prm->getCurrentValueAsText() + " " + prm->getLabel()).trim().toUpperCase();
        };
    };
    pitchStep = std::make_unique<Stepper> ("PITCH", paramText ("pitch"), [this] (int d) { stepParam ("pitch", d); });
    auto deckParam = [this] (const char* sampleId, const char* drumId)
    {
        return [this, sampleId, drumId] { return proc.getEditDeck() == SliceCrateProcessor::drumDeck ? juce::String (drumId) : juce::String (sampleId); };
    };
    auto volId = deckParam ("gain", "drumGain"), modeId = deckParam ("mode", "drumMode");
    volumeStep = std::make_unique<Stepper> (
        "VOLUME",
        [this, volId]
        {
            auto* prm = proc.params.getParameter (volId());
            return (prm->getCurrentValueAsText() + " " + prm->getLabel()).trim().toUpperCase();
        },
        [this, volId] (int d) { stepParam (volId(), d); });
    modeStep = std::make_unique<Stepper> (
        "MODE", [this, modeId] { return proc.params.getParameter (modeId())->getCurrentValueAsText().toUpperCase(); },
        [this, modeId] (int d) { stepParam (modeId(), d); });
    chopStep = std::make_unique<Stepper> (
        "CHOP",
        [this]
        {
            static const char* names[] = { "PHRASES", "TRANSIENTS", "GRID" };
            return juce::String (names[(int) proc.getChopMode()]);
        },
        [this] (int d) { proc.setChopMode ((ChopMode) (((int) proc.getChopMode() + d + 3) % 3)); });
    slicesStep = std::make_unique<Stepper> (
        "SLICES", [this] { return juce::String (proc.getNumSlices()); },
        [this] (int d) { proc.setNumSlices (juce::jlimit (1, SliceCrateProcessor::numPads, proc.getNumSlices() + d)); });
    genreStep = std::make_unique<Stepper> (
        "GENRE", [this] { return genreIndex == 0 ? juce::String ("ANY") : genres()[genreIndex - 1].toUpperCase(); },
        [this] (int d)
        {
            const int n = genres().size() + 1;
            genreIndex = (genreIndex + d + n) % n;
        });
    for (auto* s : { pitchStep.get(), volumeStep.get(), modeStep.get(), chopStep.get(), slicesStep.get(), genreStep.get() })
        addAndMakeVisible (s);

    for (auto* b : { &backButton, &digButton, &prevButton, &nextButton, &loadButton, &folderButton, &rechopButton, &halfButton,
                     &doubleButton, &leftButton, &rightButton, &exportButton })
        addAndMakeVisible (b);
    digButton.setTooltip ("Pull a random record from the crate");
    digButton.onClick = [this] { proc.digRandom (genreIndex == 0 ? juce::String() : genres()[genreIndex - 1]); };
    backButton.onClick = [this] { proc.goBack(); };
    backButton.setTooltip ("Go back to the previous record you were on, with its chops");
    prevButton.setTooltip ("Previous record in the crate");
    nextButton.setTooltip ("Next record in the crate");
    prevButton.onClick = [this] { proc.stepRecord (-1); };
    nextButton.onClick = [this] { proc.stepRecord (1); };
    loadButton.onClick = [this] { openFile(); };
    folderButton.onClick = [this] { chooseFolder(); };
    rechopButton.onClick = [this] { proc.rechop(); };
    halfButton.onClick = [this] { proc.scalePad (selectedPad, 0.5); };
    doubleButton.onClick = [this] { proc.scalePad (selectedPad, 2.0); };
    leftButton.onClick = [this] { proc.nudgePad (selectedPad, -1); };
    rightButton.onClick = [this] { proc.nudgePad (selectedPad, 1); };
    exportButton.onClick = [this]
    {
        auto f = proc.exportPad (selectedPad);
        if (f.existsAsFile())
            f.revealToUser();
    };

    for (auto* t : { &gateToggle, &chokeToggle, &syncToggle, &linkToggle, &lockToggle })
        addAndMakeVisible (t);
    linkToggle.setTooltip ("Playing a sample pad also runs the LINK drum loop (pick it on the DRUMS deck)");
    lockToggle.setTooltip ("Drums follow the sample's tempo (and pitch), tape style");
    linkAtt = std::make_unique<ButtonAttachment> (proc.params, "link", linkToggle);
    lockAtt = std::make_unique<ButtonAttachment> (proc.params, "lock", lockToggle);

    for (auto* t : { &sampleTab, &drumTab })
    {
        t->setClickingTogglesState (false);
        t->getProperties().set ("dark", true);
        addAndMakeVisible (t);
    }
    sampleTab.setTooltip ("Edit the sample deck (MIDI C1-D#2)");
    drumTab.setTooltip ("Edit the drums deck (MIDI E2-G3)");
    sampleTab.onClick = [this] { proc.setEditDeck (SliceCrateProcessor::sampleDeck); refreshDeck(); };
    drumTab.onClick = [this] { proc.setEditDeck (SliceCrateProcessor::drumDeck); refreshDeck(); };
    gateToggle.setTooltip ("One-shot mode: stop when the key is released");
    chokeToggle.setTooltip ("A new pad cuts off the one that's playing");
    syncToggle.setTooltip ("Speed the record up/down (tape style) to your DAW's tempo");
    gateAtt = std::make_unique<ButtonAttachment> (proc.params, "gate", gateToggle);
    chokeAtt = std::make_unique<ButtonAttachment> (proc.params, "choke", chokeToggle);
    syncAtt = std::make_unique<ButtonAttachment> (proc.params, "sync", syncToggle);

    // Stems: only on builds with the splitter (Windows)
    if (StemSplitter::isEnabled())
    {
        for (int i = 0; i < StemSplitter::numStems; ++i)
        {
            auto& b = stemButtons[(size_t) i];
            auto& s = soloButtons[(size_t) i];
            b.setButtonText (StemSplitter::stemName (i));
            s.setButtonText ("S");
            b.getProperties().set ("dark", true);
            s.getProperties().set ("dark", true);
            b.onClick = [this, i] { proc.setStemMute (i, ! proc.getStemMute (i)); };
            s.onClick = [this, i] { proc.setStemSolo (i, ! proc.getStemSolo (i)); };
            b.setTooltip ("Mute/unmute this stem");
            s.setTooltip ("Solo this stem");
            addAndMakeVisible (b);
            addAndMakeVisible (s);
        }
        splitButton.onClick = [this] { proc.splitStems(); };
        splitButton.setTooltip ("Split this record into vox / drums / bass / music with Demucs");
        addAndMakeVisible (splitButton);
    }

    addAndMakeVisible (waveform);
    waveform.onSelectPad = [this] (int i) { selectPad (i); };
    for (int i = 0; i < SliceCrateProcessor::numPads; ++i)
    {
        auto* pad = pads.add (new PadButton (proc, i));
        pad->onSelect = [this] (int idx) { selectPad (idx); };
        addAndMakeVisible (pad);
    }
    selectPad (0);
    refreshStemButtons();
    lastHeads.fill (-1.0f);
    refreshDeck();

    proc.addChangeListener (this);
    setSize (1060, StemSplitter::isEnabled() ? 800 : 756);
    startTimerHz (30);
}

SliceCrateEditor::~SliceCrateEditor()
{
    proc.removeChangeListener (this);
    setLookAndFeel (nullptr);
}

juce::StringArray SliceCrateEditor::genres() const
{
    return proc.getLibrary().getGenres();
}

void SliceCrateEditor::stepParam (const juce::String& id, int dir)
{
    auto* prm = dynamic_cast<juce::RangedAudioParameter*> (proc.params.getParameter (id));
    if (prm == nullptr)
        return;
    const auto& range = prm->getNormalisableRange();
    const float stepSize = id == "gain" ? 1.0f : 1.0f;
    auto v = juce::jlimit (range.start, range.end, range.convertFrom0to1 (prm->getValue()) + (float) dir * stepSize);
    if (id == "mode" || id == "drumMode") // wrap around for choices
        v = (float) (((int) range.convertFrom0to1 (prm->getValue()) + dir + 2) % 2);
    prm->beginChangeGesture();
    prm->setValueNotifyingHost (range.convertTo0to1 (v));
    prm->endChangeGesture();
}

void SliceCrateEditor::refreshStemButtons()
{
    if (! StemSplitter::isEnabled())
        return;
    auto s = proc.getSample();
    const bool has = s != nullptr && s->hasStems();
    for (int i = 0; i < StemSplitter::numStems; ++i)
    {
        stemButtons[(size_t) i].setEnabled (has);
        soloButtons[(size_t) i].setEnabled (has);
        // Lit = audible
        stemButtons[(size_t) i].setToggleState (has && ! proc.getStemMute (i), juce::dontSendNotification);
        soloButtons[(size_t) i].setToggleState (has && proc.getStemSolo (i), juce::dontSendNotification);
    }
    splitButton.setEnabled (s != nullptr && ! has && ! proc.isSplitting());
    splitButton.setButtonText (proc.isSplitting() ? "SPLITTING..." : has ? "SPLIT DONE" : "SPLIT STEMS");
}

void SliceCrateEditor::refreshDeck()
{
    const bool drums = proc.getEditDeck() == SliceCrateProcessor::drumDeck;
    sampleTab.setToggleState (! drums, juce::dontSendNotification);
    drumTab.setToggleState (drums, juce::dontSendNotification);
    volumeStep->setLabel (drums ? "DRUM VOL" : "VOLUME");
    modeStep->setLabel (drums ? "DRUM MODE" : "MODE");
    genreIndex = 0;
    lastHeads.fill (-1.0f);
    backButton.setEnabled (proc.canGoBack());
    refreshStemButtons();
    selectPad (drums ? proc.getLinkPad() : 0);
    for (auto* c : getChildren())
        c->repaint();
}

void SliceCrateEditor::selectPad (int p)
{
    selectedPad = juce::jlimit (0, SliceCrateProcessor::numPads - 1, p);
    if (proc.getEditDeck() == SliceCrateProcessor::drumDeck && p < proc.getNumActivePads())
        proc.setLinkPad (selectedPad); // the selected drum pad is the one LINK plays
    waveform.selectedPad = selectedPad;
    for (auto* pad : pads)
        pad->selected = false;
    pads[selectedPad]->selected = true;
    repaint();
}

void SliceCrateEditor::openFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Load a record", juce::File::getSpecialLocation (juce::File::userHomeDirectory),
                                                   Library::audioWildcard());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              if (fc.getResult().existsAsFile())
                                  proc.loadFile (fc.getResult());
                          });
}

void SliceCrateEditor::chooseFolder()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose your crate (sample library) folder", proc.getLibrary().getUserFolder());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [this] (const juce::FileChooser& fc)
                          {
                              if (fc.getResult().isDirectory())
                              {
                                  proc.getLibrary().setUserFolder (fc.getResult());
                                  genreIndex = 0;
                                  repaint();
                              }
                          });
}

bool SliceCrateEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (Library::isAudioFile (juce::File (f)))
            return true;
    return false;
}

void SliceCrateEditor::filesDropped (const juce::StringArray& files, int, int)
{
    dropHover = false;
    // Every dropped song goes into the crate; the first one gets loaded and chopped
    bool loaded = false;
    for (auto& f : files)
    {
        juce::File file (f);
        if (! Library::isAudioFile (file))
            continue;
        if (! loaded)
        {
            proc.loadFile (file);
            loaded = true;
        }
        else
            proc.getLibrary().addToCrate (file);
    }
    repaint();
}

void SliceCrateEditor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    backButton.setEnabled (proc.canGoBack());
    refreshStemButtons();
    repaint();
}

void SliceCrateEditor::timerCallback()
{
    // Only repaint what actually moved: playing pads + the waveform's playheads
    bool playing = false;
    for (int p = 0; p < SliceCrateProcessor::numPads; ++p)
    {
        const float head = proc.getPadPlayhead (p);
        playing = playing || head >= 0.0f;
        if (head >= 0.0f || lastHeads[(size_t) p] >= 0.0f)
            pads[p]->repaint();
        lastHeads[(size_t) p] = head;
    }
    if (playing || wasPlaying)
        waveform.repaint();
    wasPlaying = playing;
    const int deckBits = (proc.isDeckPlaying (0) ? 1 : 0) | (proc.isDeckPlaying (1) ? 2 : 0);
    if (deckBits != lastDeckBits)
        repaint (nameBar);
    lastDeckBits = deckBits;

    const bool busy = proc.isLoading() || proc.isSplitting();
    if (busy || wasBusy)
    {
        repaint (progressBar);
        repaint (headerArea);
    }
    wasBusy = busy;
}

void SliceCrateEditor::paint (juce::Graphics& g)
{
    g.fillAll (Retro::frame);

    // Header panel: logo + record card
    Retro::bevel (g, headerArea.toFloat(), true);
    auto h = headerArea.reduced (16, 10).toFloat();
    auto logo = h.removeFromTop (52.0f);
    g.setFont (Retro::font (36.0f));
    g.setColour (Retro::ink);
    g.drawText ("SLICECRATE", logo.translated (3.0f, 3.0f), juce::Justification::centredLeft);
    g.setColour (Retro::cream);
    g.drawText ("SLICECRATE", logo, juce::Justification::centredLeft);

    h.removeFromTop (8.0f);
    auto s = proc.getSample();
    g.setColour (Retro::ink);
    if (proc.isLoading())
    {
        g.setFont (Retro::font (16.0f));
        g.drawText ("DIGGING THROUGH THE CRATE...", h.removeFromTop (24.0f), juce::Justification::centredLeft);
    }
    else if (s != nullptr)
    {
        g.setFont (Retro::font (24.0f));
        g.drawText (s->record.title.toUpperCase(), h.removeFromTop (28.0f), juce::Justification::centredLeft, true);
        g.setFont (Retro::font (16.0f, false));
        g.drawText (s->record.artist.toUpperCase(), h.removeFromTop (22.0f), juce::Justification::centredLeft, true);
        juce::String info;
        info << juce::String (s->bpm, s->bpm == std::floor (s->bpm) ? 0 : 1) << " BPM";
        if (s->record.key.isNotEmpty())
            info << "   KEY " << s->record.key;
        info << "   " << s->record.genre.toUpperCase();
        if (! s->record.builtIn)
            info << "   (TEMPO EST.)";
        g.drawText (info, h.removeFromTop (22.0f), juce::Justification::centredLeft, true);
    }

    // Name bar
    Retro::bevel (g, nameBar.toFloat(), true);
    auto nb = nameBar.toFloat().reduced (14.0f, 0.0f);
    juce::String name = s != nullptr ? s->record.title : juce::String ("---");
    juce::ignoreUnused (name);
    auto titleOf = [this] (int d)
    {
        auto smp = proc.getSampleOf (d);
        return smp != nullptr ? smp->record.title.toUpperCase() : juce::String ("---");
    };
    auto half = nb.withWidth (nb.getWidth() * 0.5f);
    for (int d = 0; d < SliceCrateProcessor::numDecks; ++d)
    {
        auto area = d == 0 ? half : nb.withTrimmedLeft (half.getWidth());
        const bool editing = proc.getEditDeck() == d;
        const bool playing = proc.isDeckPlaying (d);
        auto led = area.removeFromLeft (14.0f).withSizeKeepingCentre (10.0f, 10.0f);
        g.setColour (playing ? Retro::led : Retro::ledOff);
        g.fillRect (led);
        area.removeFromLeft (8.0f);
        Retro::embossed (g, d == 0 ? "SAMPLE:" : "DRUMS:", area, juce::Justification::centredLeft, 16.0f);
        g.setFont (Retro::font (16.0f, editing));
        g.setColour (editing ? Retro::ink : Retro::ink.withAlpha (0.6f));
        g.drawText (titleOf (d), area.withTrimmedLeft (d == 0 ? 112.0f : 100.0f), juce::Justification::centredLeft, true);
    }

    // Green bar under the scope: selected region on the record, or split progress
    g.setColour (Retro::scopeBg);
    g.fillRect (progressBar);
    auto pb = progressBar.toFloat().reduced (1.0f);
    if (proc.isSplitting())
    {
        g.setColour (Retro::wave);
        g.fillRect (pb.withWidth (pb.getWidth() * proc.getSplitProgress()));
    }
    else if (s != nullptr && proc.getPad (selectedPad).length() > 0)
    {
        auto total = (float) s->audio.getNumSamples();
        auto sl = proc.getPad (selectedPad);
        g.setColour (Retro::waveDim);
        g.fillRect (pb);
        g.setColour (Retro::wave);
        g.fillRect (pb.getX() + pb.getWidth() * (float) sl.start / total, pb.getY(), pb.getWidth() * (float) sl.length() / total, pb.getHeight());
    }

    // Stem status line
    if (StemSplitter::isEnabled())
    {
        auto status = proc.getSplitStatus();
        if (! StemSplitter::isInstalled())
            status = "STEM SPLITTER NOT SET UP: RUN SETUP-STEMS-WINDOWS.BAT";
        Retro::bevel (g, stemsArea.toFloat(), false, Retro::panelDark);
        g.setColour (Retro::ink);
        g.setFont (Retro::font (12.0f, false));
        g.drawFittedText (status.toUpperCase(), stemsArea.reduced (8, 2), juce::Justification::centredLeft, 2);
    }

    g.setColour (Retro::panel.darker (0.2f));
    g.setFont (Retro::font (12.0f, false));
    g.drawText ("MIDI C1-D#2 = SAMPLE PADS  /  E2-G3 = DRUM PADS  /  DRAG A PAD INTO YOUR DAW  /  DROP MP3S HERE  /  SHIFT-DRAG = NO SNAP",
                getLocalBounds().removeFromBottom (22).reduced (12, 0), juce::Justification::centredLeft);
}

void SliceCrateEditor::paintOverChildren (juce::Graphics& g)
{
    if (! dropHover)
        return;
    g.setColour (Retro::scopeBg.withAlpha (0.75f));
    g.fillRect (getLocalBounds());
    g.setColour (Retro::wave);
    g.drawRect (getLocalBounds().reduced (10), 4);
    g.setFont (Retro::font (32.0f));
    g.drawText ("DROP TO ADD TO THE CRATE + CHOP", getLocalBounds(), juce::Justification::centred);
}

void SliceCrateEditor::resized()
{
    auto area = getLocalBounds().reduced (8);
    area.removeFromBottom (18);
    const int gap = 4;

    // Top: steppers on the left, header on the right
    auto top = area.removeFromTop (6 * 36 + 5 * gap);
    auto left = top.removeFromLeft (470);
    for (auto* s : { pitchStep.get(), volumeStep.get(), modeStep.get(), chopStep.get(), slicesStep.get(), genreStep.get() })
    {
        s->setBounds (left.removeFromTop (36));
        left.removeFromTop (gap);
    }
    top.removeFromLeft (gap);
    headerArea = top;
    auto tabs = top.reduced (14, 12).removeFromTop (40);
    drumTab.setBounds (tabs.removeFromRight (120));
    tabs.removeFromRight (gap);
    sampleTab.setBounds (tabs.removeFromRight (120));
    auto hb = top.reduced (14, 12).removeFromBottom (44);
    digButton.setBounds (hb.removeFromRight (170));
    hb.removeFromRight (gap);
    nextButton.setBounds (hb.removeFromRight (50));
    hb.removeFromRight (gap);
    prevButton.setBounds (hb.removeFromRight (50));
    hb.removeFromRight (gap * 3);
    backButton.setBounds (hb.removeFromRight (110));
    area.removeFromTop (gap);

    // Name bar with LOAD / CRATE
    nameBar = area.removeFromTop (38);
    auto nb = nameBar;
    folderButton.setBounds (nb.removeFromRight (110));
    nb.removeFromRight (gap);
    loadButton.setBounds (nb.removeFromRight (100));
    nameBar = nameBar.withTrimmedRight (214 + gap);
    area.removeFromTop (gap);

    waveform.setBounds (area.removeFromTop (160));
    area.removeFromTop (gap);
    progressBar = area.removeFromTop (12);
    area.removeFromTop (gap);

    // Control grid: 2 rows
    auto row = [&] (std::initializer_list<juce::Component*> comps)
    {
        auto r = area.removeFromTop (34);
        const int w = (r.getWidth() - gap * ((int) comps.size() - 1)) / (int) comps.size();
        for (auto* c : comps)
        {
            c->setBounds (r.removeFromLeft (w));
            r.removeFromLeft (gap);
        }
        area.removeFromTop (gap);
    };
    row ({ &gateToggle, &chokeToggle, &syncToggle, &rechopButton, &exportButton });
    row ({ &halfButton, &doubleButton, &leftButton, &rightButton, &linkToggle, &lockToggle });

    if (StemSplitter::isEnabled())
    {
        auto r = area.removeFromTop (34);
        splitButton.setBounds (r.removeFromRight (170));
        r.removeFromRight (gap);
        stemsArea = r.removeFromRight (230);
        r.removeFromRight (gap);
        const int w = (r.getWidth() - gap * 7) / 4;
        for (int i = 0; i < StemSplitter::numStems; ++i)
        {
            auto cell = r.removeFromLeft (w);
            soloButtons[(size_t) i].setBounds (cell.removeFromRight (34));
            cell.removeFromRight (2);
            stemButtons[(size_t) i].setBounds (cell);
            r.removeFromLeft (gap);
        }
        area.removeFromTop (gap);
    }

    // Pads: 8 x 2
    const int cols = 8, rows = 2;
    const int pw = area.getWidth() / cols, ph = area.getHeight() / rows;
    for (int i = 0; i < pads.size(); ++i)
        pads[i]->setBounds (area.getX() + (i % cols) * pw, area.getY() + (i / cols) * ph, pw, ph);
}
