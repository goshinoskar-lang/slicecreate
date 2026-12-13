#pragma once

#include "PluginProcessor.h"

// Retro 16-bit tracker look: taupe bevelled panels, pixel font, green-on-black scopes.
namespace Retro
{
const juce::Colour frame { 0xff0c0b0a }, panel { 0xffa69a85 }, panelDark { 0xff8c806c }, light { 0xffddd5c5 },
    shadow { 0xff574e42 }, ink { 0xff2a241d }, cream { 0xfff3eee2 }, scopeBg { 0xff000000 }, wave { 0xffa6f07f },
    waveDim { 0xff3f6b2e }, led { 0xff7be05a }, ledOff { 0xff5a5145 };
juce::Colour slice (int i); // muted per-pad tag colours

juce::Font font (float height, bool bold = true);
void bevel (juce::Graphics&, juce::Rectangle<float>, bool raised, juce::Colour fill = panel);
// Light text with a dark drop shadow, like the labels in old tracker UIs
void embossed (juce::Graphics&, const juce::String&, juce::Rectangle<float>, juce::Justification, float height);
} // namespace Retro

class RetroLookAndFeel : public juce::LookAndFeel_V4
{
public:
    RetroLookAndFeel();
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool over, bool down) override;
};

// "LABEL  [ value ]  +  -" row, the core control of the retro UI
class Stepper : public juce::Component
{
public:
    Stepper (juce::String labelText, std::function<juce::String()> getText, std::function<void (int)> onStep);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    int labelWidth = 150;
    void setLabel (const juce::String& l) { label = l; repaint(); }

private:
    juce::String label;
    std::function<juce::String()> getText;
    std::function<void (int)> step;
    juce::TextButton up { "+" }, down { "-" };
};

class WaveformView : public juce::Component
{
public:
    explicit WaveformView (SliceCrateProcessor& p) : proc (p) {}
    std::function<void (int)> onSelectPad;
    int selectedPad = 0;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;

private:
    enum class DragMode { none, move, startEdge, endEdge };
    float xFor (juce::int64 sample, juce::int64 total) const;
    juce::int64 sampleFor (float x, juce::int64 total) const;
    juce::int64 snap (juce::int64 pos, bool free) const;
    DragMode hitTestSelected (float x) const;
    juce::Rectangle<float> waveArea() const { return getLocalBounds().toFloat().reduced (10.0f, 6.0f).withTrimmedTop (20.0f); }

    void renderBackground (juce::Graphics&, juce::Rectangle<float> bounds);
    juce::int64 stateKey() const;

    SliceCrateProcessor& proc;
    // The waveform/flags only change when the record or slices do, so they're drawn once
    // into an image; per-frame repaints just blit it and draw playheads (keeps the UI light).
    juce::Image cache;
    juce::int64 cacheKey = 0;
    DragMode dragMode = DragMode::none;
    Slice dragOrigin;
};

class PadButton : public juce::Component
{
public:
    PadButton (SliceCrateProcessor& p, int idx) : proc (p), index (idx) {}
    std::function<void (int)> onSelect;
    bool selected = false;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    SliceCrateProcessor& proc;
    const int index;
    bool pressed = false, dragging = false;
    // Cached mini-waveform (recomputed only when the slice or record changes)
    std::vector<float> mags;
    Slice cachedSlice;
    const void* cachedSample = nullptr;
    int cachedWidth = 0;
};

class SliceCrateEditor : public juce::AudioProcessorEditor,
                         public juce::FileDragAndDropTarget,
                         private juce::ChangeListener,
                         private juce::Timer
{
public:
    explicit SliceCrateEditor (SliceCrateProcessor&);
    ~SliceCrateEditor() override;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dropHover = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dropHover = false; repaint(); }
    void filesDropped (const juce::StringArray& files, int, int) override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void selectPad (int p);
    void openFile();
    void chooseFolder();
    void stepParam (const juce::String& id, int dir);
    void refreshStemButtons();
    juce::StringArray genres() const;

    SliceCrateProcessor& proc;
    RetroLookAndFeel lnf;

    std::unique_ptr<Stepper> pitchStep, volumeStep, modeStep, chopStep, slicesStep, genreStep;
    int genreIndex = 0; // 0 = any

    juce::TextButton digButton { "DIG" }, backButton { "BACK" }, prevButton { "<" }, nextButton { ">" }, loadButton { "LOAD" }, folderButton { "CRATE" };

    juce::TextButton rechopButton { "RE-CHOP" }, halfButton { "1/2 LEN" }, doubleButton { "2X LEN" }, leftButton { "< BEAT" },
        rightButton { "BEAT >" }, exportButton { "SHOW WAV" };
    juce::ToggleButton gateToggle { "GATE" }, chokeToggle { "CHOKE" }, syncToggle { "SYNC" }, linkToggle { "LINK" }, lockToggle { "LOCK" };
    juce::TextButton sampleTab { "SAMPLE" }, drumTab { "DRUMS" };
    void refreshDeck();

    std::array<juce::TextButton, StemSplitter::numStems> stemButtons, soloButtons;
    juce::TextButton splitButton { "SPLIT STEMS" };

    WaveformView waveform;
    juce::OwnedArray<PadButton> pads;
    int selectedPad = 0;
    bool wasPlaying = false, dropHover = false, wasBusy = false;
    int lastDeckBits = 0;
    std::array<float, SliceCrateProcessor::numPads> lastHeads {};

    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    std::unique_ptr<ButtonAttachment> gateAtt, chokeAtt, syncAtt, linkAtt, lockAtt;
    std::unique_ptr<juce::FileChooser> chooser;

    juce::Rectangle<int> headerArea, nameBar, progressBar, stemsArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SliceCrateEditor)
};
