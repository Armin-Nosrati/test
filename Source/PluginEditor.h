#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

namespace refmatch::ui
{
inline const juce::Colour cBg      { 0xff12151a };
inline const juce::Colour cPanel   { 0xff1a1f27 };
inline const juce::Colour cEdge    { 0xff2a313c };
inline const juce::Colour cText    { 0xffdde3ec };
inline const juce::Colour cMuted   { 0xff8590a0 };
inline const juce::Colour cRef     { 0xff4fd1c5 };
inline const juce::Colour cLive    { 0xffffa044 };
inline const juce::Colour cTooMuch { 0xffef5350 };
inline const juce::Colour cTooLess { 0xff4aa3ff };
inline const juce::Colour cOk      { 0xff5fcf80 };
inline const juce::Colour cWarn    { 0xffffc857 };

inline juce::Font font (float h, bool bold = false)
{
    return juce::Font (juce::FontOptions (h, bold ? juce::Font::bold : juce::Font::plain));
}

inline juce::String fmtHz (double hz)
{
    if (hz < 1000.0) return juce::String ((int) std::lround (hz)) + " Hz";
    juce::String s (hz / 1000.0, 1);
    if (s.endsWith (".0")) s = s.dropLastCharacters (2);
    return s + " kHz";
}

inline juce::String fmtDb (float v, int dp = 1)
{
    if (std::abs (v) < 0.5f * std::pow (10.0f, (float) -dp)) v = 0.0f;
    return (v > 0 ? "+" : "") + juce::String (v, dp) + " dB";
}

// Maps frequency <-> x on a 20 Hz..20 kHz log axis
inline float xForFreq (double f, juce::Rectangle<float> r)
{
    return r.getX() + (float) ((std::log10 (f) - std::log10 (20.0)) / 3.0) * r.getWidth();
}

inline double bandIndexForX (float x, juce::Rectangle<float> r)
{
    const double f = 20.0 * std::pow (10.0, 3.0 * (double) (x - r.getX()) / (double) r.getWidth());
    return 3.0 * std::log2 (f / bandCentre (0));
}

inline int lastValid (const ValidArray& v)
{
    int last = -1;
    for (int i = 0; i < kNumBands; ++i) if (v[(size_t) i]) last = i;
    return last;
}

// Catmull-Rom interpolation across band indices (uniform in log-frequency)
inline float evalCurve (const BandArray& v, int last, double u)
{
    u = juce::jlimit (0.0, (double) last, u);
    int i = (int) std::floor (u);
    if (i >= last) i = std::max (0, last - 1);
    const float t = (float) (u - i);
    auto at = [&] (int k) { return v[(size_t) juce::jlimit (0, last, k)]; };
    const float p0 = at (i - 1), p1 = at (i), p2 = at (i + 1), p3 = at (i + 2);
    return 0.5f * ((2.0f * p1) + (-p0 + p2) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t * t
                   + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t * t * t);
}

//==============================================================================
class SpectrumView : public juce::Component
{
public:
    void setData (const Comparison& c) { data = c; repaint(); }
    void paint (juce::Graphics& g) override;
private:
    Comparison data;
};

class DiffView : public juce::Component
{
public:
    void setData (const Comparison& c) { data = c; repaint(); }
    void paint (juce::Graphics& g) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }
private:
    juce::Rectangle<float> plotArea() const;
    Comparison data;
    int hover = -1;
};

class ZonesPanel : public juce::Component
{
public:
    void setData (const Comparison& c, Anchor a) { data = c; anchor = a; repaint(); }
    void paint (juce::Graphics& g) override;
private:
    Comparison data;
    Anchor anchor = Anchor::Loudness;
};

class ReferencePanel : public juce::Component
{
public:
    explicit ReferencePanel (ReferenceLibrary& lib);
    void setEntries (std::vector<ReferenceLibrary::Entry> e) { entries = std::move (e); repaint(); }
    void setDragHighlight (bool b) { dragOver = b; repaint(); }
    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent& e) override;

    std::function<void()> onLoad;
private:
    juce::Rectangle<int> listArea() const { return getLocalBounds().reduced (10).withTrimmedTop (74).withTrimmedBottom (4); }
    ReferenceLibrary& library;
    std::vector<ReferenceLibrary::Entry> entries;
    juce::TextButton loadButton { "Load reference(s)..." }, clearButton { "Clear all" };
    bool dragOver = false;
};
} // namespace refmatch::ui

//==============================================================================
class RefMatchEditor : public juce::AudioProcessorEditor,
                       public juce::FileDragAndDropTarget,
                       private juce::Timer
{
public:
    explicit RefMatchEditor (RefMatchProcessor&);
    ~RefMatchEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { refPanel.setDragHighlight (true); }
    void fileDragExit (const juce::StringArray&) override { refPanel.setDragHighlight (false); }

private:
    void timerCallback() override;
    void chooseFiles();

    RefMatchProcessor& processor;

    refmatch::ui::ReferencePanel refPanel;
    refmatch::ui::SpectrumView spectrum;
    refmatch::ui::DiffView diffView;
    refmatch::ui::ZonesPanel zones;

    juce::Label avgLabel { {}, "Averaging" }, anchorLabel { {}, "Level match" }, tolLabel { {}, "Tolerance" };
    juce::ComboBox avgBox, anchorBox;
    juce::Slider tolSlider;
    juce::TextButton resetButton { "Reset analysis" };
    juce::Label statusLabel;

    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> avgAttach, anchorAttach;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> tolAttach;
    std::unique_ptr<juce::FileChooser> chooser;

    int lastFrames = -1, lastVersion = -1;
    float lastTol = -1.0f, lastAnchor = -1.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RefMatchEditor)
};
