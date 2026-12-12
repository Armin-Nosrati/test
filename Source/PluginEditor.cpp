#include "PluginEditor.h"

using namespace refmatch;
using namespace refmatch::ui;

namespace
{
const char* kAudioPatterns = "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg;*.m4a";

juce::Colour statusColour (int status) { return status > 0 ? cTooMuch : (status < 0 ? cTooLess : cOk); }

void drawPanel (juce::Graphics& g, juce::Rectangle<float> b)
{
    g.setColour (cPanel);
    g.fillRoundedRectangle (b, 8.0f);
    g.setColour (cEdge);
    g.drawRoundedRectangle (b.reduced (0.5f), 8.0f, 1.0f);
}

void drawMessage (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& text)
{
    g.setColour (cMuted);
    g.setFont (font (15.0f));
    g.drawFittedText (text, r.toNearestInt(), juce::Justification::centred, 3);
}
} // namespace

//==============================================================================
void SpectrumView::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    drawPanel (g, b);
    g.setColour (cText);
    g.setFont (font (13.0f, true));
    g.drawText ("Tonal balance (both tracks at the same loudness)", 14, 8, 360, 18, juce::Justification::left);

    auto plot = b.withTrimmedLeft (44).withTrimmedRight (14).withTrimmedTop (34).withTrimmedBottom (24);
    if (! data.hasRef && ! data.hasLive)
    {
        drawMessage (g, plot, "Load a reference track on the left, then press play on your track.");
        return;
    }

    // value range
    float hi = -1.0e9f, lo = 1.0e9f;
    for (size_t i = 0; i < (size_t) kNumBands; ++i)
    {
        if (data.hasRef && data.refValid[i]) { hi = std::max (hi, std::max (data.ref[i], data.refMax[i])); lo = std::min (lo, std::min (data.ref[i], data.refMin[i])); }
        if (data.hasLive && data.liveValid[i]) { hi = std::max (hi, data.live[i]); lo = std::min (lo, data.live[i]); }
    }
    if (hi < lo) return;
    float top = std::ceil ((hi + 3.0f) / 10.0f) * 10.0f;
    float bottom = std::floor ((lo - 3.0f) / 10.0f) * 10.0f;
    if (top - bottom < 40.0f) bottom = top - 40.0f;

    auto yFor = [&] (float v) { return plot.getY() + (top - v) / (top - bottom) * plot.getHeight(); };

    // grid
    g.setFont (font (11.0f));
    for (float v = bottom; v <= top + 0.01f; v += 10.0f)
    {
        g.setColour (cEdge);
        g.drawHorizontalLine ((int) yFor (v), plot.getX(), plot.getRight());
        g.setColour (cMuted);
        g.drawText (juce::String ((int) v), (int) b.getX() + 4, (int) yFor (v) - 7, 36, 14, juce::Justification::right);
    }
    const double ticks[] = { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 };
    for (double f : ticks)
    {
        const float x = xForFreq (f, plot);
        g.setColour (cEdge);
        g.drawVerticalLine ((int) x, plot.getY(), plot.getBottom());
        g.setColour (cMuted);
        g.drawText (f >= 1000 ? juce::String ((int) (f / 1000)) + "k" : juce::String ((int) f),
                    (int) x - 20, (int) plot.getBottom() + 4, 40, 14, juce::Justification::centred);
    }

    const int lastRef = data.hasRef ? lastValid (data.refValid) : -1;
    const int lastLive = data.hasLive ? lastValid (data.liveValid) : -1;
    const int x0 = (int) plot.getX(), x1 = (int) plot.getRight();

    // spread between several references
    if (data.hasRef && data.numRefs > 1 && lastRef > 1)
    {
        juce::Path band;
        for (int x = x0; x <= x1; x += 2)
        {
            const float y = yFor (evalCurve (data.refMax, lastRef, bandIndexForX ((float) x, plot)));
            x == x0 ? band.startNewSubPath ((float) x, y) : band.lineTo ((float) x, y);
        }
        for (int x = x1; x >= x0; x -= 2)
            band.lineTo ((float) x, yFor (evalCurve (data.refMin, lastRef, bandIndexForX ((float) x, plot))));
        band.closeSubPath();
        g.setColour (cRef.withAlpha (0.13f));
        g.fillPath (band);
    }

    // shaded difference
    if (data.hasBoth && lastRef > 1 && lastLive > 1)
    {
        const int lastBoth = std::min (lastRef, lastLive);
        for (int x = x0; x <= x1; ++x)
        {
            const double u = bandIndexForX ((float) x, plot);
            const float yr = yFor (evalCurve (data.ref, lastBoth, u));
            const float yl = yFor (evalCurve (data.live, lastBoth, u));
            g.setColour ((yl < yr ? cTooMuch : cTooLess).withAlpha (0.28f));
            g.fillRect ((float) x, std::min (yl, yr), 1.0f, std::abs (yl - yr));
        }
    }

    auto strokeCurve = [&] (const BandArray& v, int last, juce::Colour c)
    {
        if (last < 2) return;
        juce::Path p;
        for (int x = x0; x <= x1; ++x)
        {
            const float y = yFor (evalCurve (v, last, bandIndexForX ((float) x, plot)));
            x == x0 ? p.startNewSubPath ((float) x, y) : p.lineTo ((float) x, y);
        }
        g.setColour (c);
        g.strokePath (p, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved));
    };
    if (data.hasRef) strokeCurve (data.ref, lastRef, cRef);
    if (data.hasLive) strokeCurve (data.live, lastLive, cLive);

    // legend
    float lx = b.getRight() - 14;
    auto legend = [&] (const juce::String& t, juce::Colour c)
    {
        const int w = (int) font (12.0f).getStringWidthFloat (t) + 22;
        lx -= (float) w;
        g.setColour (c);
        g.fillRoundedRectangle (lx, 14.0f, 10.0f, 10.0f, 3.0f);
        g.setColour (cText);
        g.setFont (font (12.0f));
        g.drawText (t, (int) lx + 15, 10, w - 15, 18, juce::Justification::left);
    };
    legend ("Your track", cLive);
    legend (data.numRefs > 1 ? "Reference (avg of " + juce::String (data.numRefs) + ")" : "Reference", cRef);

    if (! data.hasLive)
        drawMessage (g, plot.withHeight (plot.getHeight() * 0.35f), "Waiting for audio... press play on your track.");
    if (! data.hasRef)
        drawMessage (g, plot.withHeight (plot.getHeight() * 0.35f), "Load a reference track on the left to compare.");
}

//==============================================================================
juce::Rectangle<float> DiffView::plotArea() const
{
    return getLocalBounds().toFloat().withTrimmedLeft (44).withTrimmedRight (14).withTrimmedTop (30).withTrimmedBottom (24);
}

void DiffView::mouseMove (const juce::MouseEvent& e)
{
    const auto plot = plotArea();
    const int idx = (int) std::lround (bandIndexForX ((float) e.x, plot));
    hover = (idx >= 0 && idx < kNumBands && e.x >= plot.getX() && e.x <= plot.getRight()) ? idx : -1;
    repaint();
}

void DiffView::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    drawPanel (g, b);
    g.setColour (cText);
    g.setFont (font (13.0f, true));
    g.drawText ("Difference per band: your track minus reference", 14, 6, 380, 18, juce::Justification::left);

    const auto plot = plotArea();
    constexpr float range = 12.0f;
    auto yFor = [&] (float v) { return plot.getCentreY() - juce::jlimit (-range, range, v) / range * (plot.getHeight() * 0.5f); };

    g.setFont (font (11.0f));
    for (float v = -range; v <= range + 0.01f; v += 6.0f)
    {
        g.setColour (v == 0.0f ? cMuted : cEdge);
        g.drawHorizontalLine ((int) yFor (v), plot.getX(), plot.getRight());
        g.setColour (cMuted);
        g.drawText ((v > 0 ? "+" : "") + juce::String ((int) v), (int) b.getX() + 4, (int) yFor (v) - 7, 36, 14, juce::Justification::right);
    }
    const double ticks[] = { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 };
    for (double f : ticks)
    {
        const float x = xForFreq (f, plot);
        g.setColour (cMuted);
        g.drawText (f >= 1000 ? juce::String ((int) (f / 1000)) + "k" : juce::String ((int) f),
                    (int) x - 20, (int) plot.getBottom() + 4, 40, 14, juce::Justification::centred);
    }

    if (! data.hasBoth)
    {
        drawMessage (g, plot, "The comparison appears here once a reference is loaded and your track is playing.");
        return;
    }

    // tolerance zone
    g.setColour (cOk.withAlpha (0.10f));
    g.fillRect (plot.getX(), yFor (data.tolerance), plot.getWidth(), yFor (-data.tolerance) - yFor (data.tolerance));

    for (int i = 0; i < kNumBands; ++i)
    {
        if (! data.valid[(size_t) i]) continue;
        const float d = data.diff[(size_t) i];
        const float xl = xForFreq (bandLower (i), plot), xr = xForFreq (bandUpper (i), plot);
        const float y0 = yFor (0.0f), y1 = yFor (d);
        juce::Colour c = std::abs (d) <= data.tolerance ? cOk.withAlpha (0.65f) : (d > 0 ? cTooMuch : cTooLess);
        if (i == hover) c = c.brighter (0.4f);
        g.setColour (c);
        g.fillRoundedRectangle (xl + 1.0f, std::min (y0, y1), std::max (2.0f, xr - xl - 2.0f), std::max (1.5f, std::abs (y1 - y0)), 2.0f);
    }

    if (hover >= 0 && data.valid[(size_t) hover])
    {
        const float d = data.diff[(size_t) hover];
        g.setColour (cText);
        g.setFont (font (12.0f, true));
        g.drawText (fmtHz (bandCentre (hover)) + "   " + fmtDb (d) + (d > data.tolerance ? "  (too much)" : d < -data.tolerance ? "  (too little)" : "  (OK)"),
                    (int) b.getRight() - 300, 6, 288, 18, juce::Justification::right);
    }
}

//==============================================================================
void ZonesPanel::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    drawPanel (g, b);
    auto area = getLocalBounds().reduced (14, 12);

    g.setColour (cText);
    g.setFont (font (13.0f, true));
    g.drawText ("What to change", area.removeFromTop (18), juce::Justification::left);
    area.removeFromTop (6);

    if (! data.hasBoth)
    {
        drawMessage (g, area.toFloat(), "Load a reference and play your track.\nThe advice appears here.");
        return;
    }

    // match score
    auto scoreRow = area.removeFromTop (34);
    g.setFont (font (28.0f, true));
    g.setColour (data.score > 80 ? cOk : data.score > 55 ? cWarn : cTooMuch);
    g.drawText (juce::String ((int) std::lround (data.score)) + "%", scoreRow.removeFromLeft (84), juce::Justification::centredLeft);
    g.setFont (font (12.0f));
    g.setColour (cMuted);
    g.drawText ("match with the reference", scoreRow, juce::Justification::centredLeft);

    // loudness matching info
    {
        auto info = area.removeFromTop (46).reduced (0, 2);
        g.setColour (cEdge);
        g.fillRoundedRectangle (info.toFloat(), 5.0f);
        g.setColour (cText);
        g.setFont (font (11.5f));
        auto in = info.reduced (8, 3);
        if (anchor == Anchor::Loudness && data.lufsOk)
            g.drawFittedText ("Reference volume matched to yours: " + fmtDb (data.refGainLufsDb) + " (LUFS)\nRMS says " + fmtDb (data.refGainRmsDb)
                                  + ".  Yours " + juce::String (data.liveLufs, 1) + " LUFS, reference " + juce::String (data.refLufs, 1) + " LUFS",
                              in, juce::Justification::centredLeft, 3);
        else if (anchor == Anchor::Rms)
            g.drawFittedText ("Reference volume matched to yours: " + fmtDb (data.refGainRmsDb) + " (RMS)\nLUFS says " + fmtDb (data.refGainLufsDb), in, juce::Justification::centredLeft, 3);
        else
            g.drawFittedText ("Compared at the mids (315 Hz - 3 kHz).\nLoudness gain would be " + fmtDb (data.refGainLufsDb) + " (LUFS)", in, juce::Justification::centredLeft, 3);
    }
    area.removeFromTop (6);

    const auto& defs = zoneDefs();
    const int rowH = std::min (54, area.getHeight() / (int) defs.size());
    for (size_t i = 0; i < defs.size(); ++i)
    {
        auto row = area.removeFromTop (rowH);
        const auto& z = data.zones[i];
        const auto& d = defs[i];
        auto left = row.removeFromLeft (row.getWidth() * 45 / 100);

        g.setColour (cEdge);
        g.drawHorizontalLine (row.getY(), (float) row.getX() - 150.0f, (float) row.getRight());

        g.setColour (cText);
        g.setFont (font (13.0f, true));
        g.drawText (d.name, left.withHeight (left.getHeight() / 2 + 4), juce::Justification::bottomLeft);
        g.setColour (cMuted);
        g.setFont (font (11.0f));
        g.drawText (fmtHz (d.loHz) + " - " + fmtHz (d.hiHz), left.withTrimmedTop (left.getHeight() / 2 + 4), juce::Justification::topLeft);

        if (! z.valid) continue;
        const juce::Colour c = z.uneven ? cWarn : statusColour (z.status);
        g.setColour (c);
        g.setFont (font (16.0f, true));
        g.drawText (fmtDb (z.avgDiff), row.withHeight (row.getHeight() / 2 + 4), juce::Justification::bottomRight);

        juce::String verdict;
        if (z.status > 0)       verdict = "Too much: cut ~" + juce::String (std::abs (z.suggestedDb), 1) + " dB";
        else if (z.status < 0)  verdict = "Too little: boost ~" + juce::String (std::abs (z.suggestedDb), 1) + " dB";
        else if (z.uneven)      verdict = "Uneven: " + fmtDb (z.worstDiff) + " at " + fmtHz (bandCentre (z.worstBand));
        else                    verdict = "OK";
        g.setFont (font (11.5f));
        g.drawText (verdict, row.withTrimmedTop (row.getHeight() / 2 + 4), juce::Justification::topRight);
    }

    g.setColour (cMuted);
    g.setFont (font (10.5f));
    g.drawFittedText ("+ means your track has more energy than the reference in that range. Use a shelf or bell EQ on your track by the suggested amount.",
                      getLocalBounds().reduced (14, 6).removeFromBottom (30), juce::Justification::bottomLeft, 2);
}

//==============================================================================
ReferencePanel::ReferencePanel (ReferenceLibrary& lib) : library (lib)
{
    addAndMakeVisible (loadButton);
    addAndMakeVisible (clearButton);
    loadButton.onClick = [this] { if (onLoad) onLoad(); };
    clearButton.onClick = [this] { library.clear(); };
}

void ReferencePanel::resized()
{
    auto a = getLocalBounds().reduced (10).withTrimmedTop (22);
    loadButton.setBounds (a.removeFromTop (28));
    a.removeFromTop (6);
    clearButton.setBounds (a.removeFromTop (26));
}

void ReferencePanel::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    drawPanel (g, b);
    if (dragOver) { g.setColour (cRef.withAlpha (0.18f)); g.fillRoundedRectangle (b, 8.0f); }

    g.setColour (cText);
    g.setFont (font (13.0f, true));
    g.drawText ("Reference tracks", 12, 8, 190, 18, juce::Justification::left);

    auto list = listArea();
    if (entries.empty())
    {
        g.setColour (cMuted);
        g.setFont (font (12.0f));
        g.drawFittedText ("Drop one or more audio files here (WAV, FLAC, MP3, AIFF...).\n\nUse tracks that are already mixed and mastered, ideally lossless.",
                          list.reduced (4), juce::Justification::topLeft, 8);
        return;
    }

    int y = list.getY();
    for (const auto& e : entries)
    {
        juce::Rectangle<int> row (list.getX(), y, list.getWidth(), 34);
        g.setColour (cEdge.withAlpha (0.6f));
        g.fillRoundedRectangle (row.toFloat().reduced (0, 1), 5.0f);

        auto box = row.withWidth (22).reduced (3).withTrimmedLeft (2).toFloat();
        g.setColour (cMuted);
        g.drawRoundedRectangle (box, 3.0f, 1.2f);
        if (e.enabled && e.status == ReferenceLibrary::Status::Ready)
        {
            g.setColour (cRef);
            g.fillRoundedRectangle (box.reduced (3.0f), 2.0f);
        }

        g.setColour (e.enabled ? cText : cMuted);
        g.setFont (font (12.5f));
        g.drawText (e.name, row.withTrimmedLeft (28).withTrimmedRight (26).withHeight (20), juce::Justification::centredLeft, true);

        juce::String sub;
        juce::Colour sc = cMuted;
        if (e.status == ReferenceLibrary::Status::Analysing) sub = "Analysing... " + juce::String ((int) (e.progress * 100)) + "%";
        else if (e.status == ReferenceLibrary::Status::Failed) { sub = e.error; sc = cTooMuch; }
        else sub = juce::String (e.result.lufs, 1) + " LUFS   " + juce::String (e.result.seconds, 0) + " s";
        g.setColour (sc);
        g.setFont (font (10.5f));
        g.drawText (sub, row.withTrimmedLeft (28).withTrimmedRight (26).withTrimmedTop (18), juce::Justification::centredLeft, true);

        g.setColour (cMuted);
        g.setFont (font (16.0f));
        g.drawText (juce::CharPointer_UTF8 ("\xc3\x97"), row.removeFromRight (26), juce::Justification::centred);
        y += 38;
    }
}

void ReferencePanel::mouseUp (const juce::MouseEvent& e)
{
    auto list = listArea();
    if (! list.contains (e.getPosition())) return;
    const int idx = (e.y - list.getY()) / 38;
    if (idx < 0 || idx >= (int) entries.size()) return;
    const auto& en = entries[(size_t) idx];
    if (e.x > list.getRight() - 26)       library.removeEntry (en.id);
    else if (e.x < list.getX() + 28)      library.setEnabled (en.id, ! en.enabled);
}

//==============================================================================
RefMatchEditor::RefMatchEditor (RefMatchProcessor& p)
    : AudioProcessorEditor (&p), processor (p), refPanel (p.library)
{
    addAndMakeVisible (refPanel);
    addAndMakeVisible (spectrum);
    addAndMakeVisible (diffView);
    addAndMakeVisible (zones);
    for (auto* l : { &avgLabel, &anchorLabel, &tolLabel })
    {
        l->setColour (juce::Label::textColourId, cMuted);
        l->setFont (font (12.0f));
        addAndMakeVisible (l);
    }
    statusLabel.setColour (juce::Label::textColourId, cMuted);
    statusLabel.setFont (font (12.0f));
    statusLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (statusLabel);

    if (auto* ap = dynamic_cast<juce::AudioParameterChoice*> (processor.apvts.getParameter ("avg")))
        avgBox.addItemList (ap->choices, 1);
    if (auto* ap = dynamic_cast<juce::AudioParameterChoice*> (processor.apvts.getParameter ("anchor")))
        anchorBox.addItemList (ap->choices, 1);
    addAndMakeVisible (avgBox);
    addAndMakeVisible (anchorBox);

    tolSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    tolSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 60, 20);
    tolSlider.setTextValueSuffix (" dB");
    addAndMakeVisible (tolSlider);
    addAndMakeVisible (resetButton);

    avgAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (processor.apvts, "avg", avgBox);
    anchorAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (processor.apvts, "anchor", anchorBox);
    tolAttach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (processor.apvts, "tol", tolSlider);

    resetButton.onClick = [this] { processor.live.requestReset(); };
    refPanel.onLoad = [this] { chooseFiles(); };

    setResizable (true, true);
    setResizeLimits (900, 580, 1800, 1100);
    setSize (1120, 700);
    startTimerHz (15);
}

RefMatchEditor::~RefMatchEditor() { stopTimer(); }

void RefMatchEditor::paint (juce::Graphics& g)
{
    g.fillAll (cBg);
    g.setColour (cText);
    g.setFont (font (20.0f, true));
    g.drawText ("RefMatch", 16, 10, 200, 28, juce::Justification::left);
    g.setColour (cMuted);
    g.setFont (font (12.0f));
    g.drawText ("Reference tonal-balance matcher", 120, 14, 300, 24, juce::Justification::left);
}

void RefMatchEditor::resized()
{
    auto a = getLocalBounds().reduced (12);
    a.removeFromTop (34);

    auto bottom = a.removeFromBottom (34);
    a.removeFromBottom (8);
    auto left = a.removeFromLeft (230);
    a.removeFromLeft (10);
    auto right = a.removeFromRight (360);
    a.removeFromRight (10);

    refPanel.setBounds (left);
    zones.setBounds (right);
    const int diffH = std::max (150, a.getHeight() / 3);
    diffView.setBounds (a.removeFromBottom (diffH));
    a.removeFromBottom (10);
    spectrum.setBounds (a);

    avgLabel.setBounds (bottom.removeFromLeft (66));
    avgBox.setBounds (bottom.removeFromLeft (120).reduced (0, 4));
    bottom.removeFromLeft (14);
    anchorLabel.setBounds (bottom.removeFromLeft (74));
    anchorBox.setBounds (bottom.removeFromLeft (170).reduced (0, 4));
    bottom.removeFromLeft (14);
    tolLabel.setBounds (bottom.removeFromLeft (64));
    tolSlider.setBounds (bottom.removeFromLeft (190));
    bottom.removeFromLeft (14);
    resetButton.setBounds (bottom.removeFromLeft (120).reduced (0, 3));
    statusLabel.setBounds (bottom);
}

bool RefMatchEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;mp3;ogg;m4a")) return true;
    return false;
}

void RefMatchEditor::filesDropped (const juce::StringArray& files, int, int)
{
    refPanel.setDragHighlight (false);
    juce::Array<juce::File> fs;
    for (auto& f : files) fs.add (juce::File (f));
    processor.library.addFiles (fs);
}

void RefMatchEditor::chooseFiles()
{
    static juce::File lastDir = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
    chooser = std::make_unique<juce::FileChooser> ("Choose reference track(s)", lastDir, kAudioPatterns);
    juce::Component::SafePointer<RefMatchEditor> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::canSelectMultipleItems,
                          [safe] (const juce::FileChooser& fc)
                          {
                              if (safe == nullptr) return;
                              const auto results = fc.getResults();
                              if (results.isEmpty()) return;
                              lastDir = results.getFirst().getParentDirectory();
                              safe->processor.library.addFiles (results);
                          });
}

void RefMatchEditor::timerCallback()
{
    const float anchorIdx = processor.apvts.getRawParameterValue ("anchor")->load();
    const float tol = processor.apvts.getRawParameterValue ("tol")->load();
    const auto anchor = (Anchor) juce::jlimit (0, 2, (int) anchorIdx);

    const auto liveRes = processor.live.getSnapshot();
    const int version = processor.library.getVersion();

    // keep the reference list fresh (progress, removals)
    if (version != lastVersion) refPanel.setEntries (processor.library.getEntries());

    if (liveRes.frames == lastFrames && version == lastVersion && tol == lastTol && anchorIdx == lastAnchor)
        return;
    lastFrames = liveRes.frames; lastVersion = version; lastTol = tol; lastAnchor = anchorIdx;

    const auto target = processor.library.buildTarget (anchor);
    const auto cmp = refmatch::compare (liveRes, target, anchor, tol);
    spectrum.setData (cmp);
    diffView.setData (cmp);
    zones.setData (cmp, anchor);

    juce::String status;
    if (! cmp.hasRef && ! cmp.hasLive) status = "Load a reference track, then play your track.";
    else if (! cmp.hasRef)             status = "Load a reference track to compare.";
    else if (! cmp.hasLive)            status = "Waiting for audio... press play on your track.";
    else                               status = "Analysed " + juce::String (liveRes.seconds, 0) + " s of your track";
    statusLabel.setText (status, juce::dontSendNotification);
}
