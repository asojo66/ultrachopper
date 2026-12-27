#include "PluginEditor.h"

namespace
{
    void setUpCaption (juce::Label& label, const juce::String& text, juce::Justification justification)
    {
        label.setText (text, juce::dontSendNotification);
        label.setFont (theme::font (17.0f));
        label.setJustificationType (justification);
        label.setBorderSize ({ 0, 0, 0, 0 });
        label.setColour (juce::Label::textColourId, theme::softInk);
    }

    void layOutKnob (juce::Rectangle<int> area, juce::Label& label, juce::Slider& slider)
    {
        label.setBounds (area.removeFromTop (17));
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, area.getWidth(), 18);
        slider.setBounds (area);
    }
}

MainPanel::Knob::Knob (juce::AudioProcessorValueTreeState& s, const char* paramID, const juce::String& name, const juce::String& tooltip)
    : attachment (s, paramID, slider)
{
    slider.setTooltip (tooltip);
    slider.setTitle (name);
    setUpCaption (label, name, juce::Justification::centred);
    addAndMakeVisible (slider);
    addAndMakeVisible (label);
}

void MainPanel::Knob::resized()
{
    layOutKnob (getLocalBounds(), label, slider);
}

MainPanel::ReadOnlyKnob::ReadOnlyKnob (const juce::String& name, double low, double high, const juce::String& tooltip)
{
    slider.setTitle (name);
    slider.setTooltip (tooltip);
    slider.setRange (low, high);
    slider.setNumDecimalPlacesToDisplay (2);
    slider.setEnabled (false);
    setUpCaption (label, name, juce::Justification::centred);
    addAndMakeVisible (slider);
    addAndMakeVisible (label);
}

void MainPanel::ReadOnlyKnob::resized()
{
    layOutKnob (getLocalBounds(), label, slider);
}

MainPanel::Choice::Choice (juce::AudioProcessorValueTreeState& s, const char* paramID, const juce::String& name, const juce::String& tooltip)
{
    setUpCaption (label, name, juce::Justification::centredLeft);
    box.addItemList (s.getParameter (paramID)->getAllValueStrings(), 1);
    box.setTooltip (tooltip);
    box.setTitle (name);
    addAndMakeVisible (label);
    addAndMakeVisible (box);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (s, paramID, box);
}

void MainPanel::Choice::resized()
{
    auto area = getLocalBounds();
    label.setBounds (area.removeFromTop (17));
    box.setBounds (area.removeFromTop (26));
}

MainPanel::Switch::Switch (juce::AudioProcessorValueTreeState& s, const char* paramID, const juce::String& name, const juce::String& tooltip)
    : juce::ToggleButton (name), attachment (s, paramID, *this)
{
    setTooltip (tooltip);
}

//==============================================================================
MainPanel::MainPanel (UltraChopperProcessor& p) : processor (p)
{
    sampleName.setFont (theme::font (17.0f));
    sampleName.setBorderSize ({ 1, 10, 1, 8 });

    keyboard.setAvailableRange (12, 119);
    keyboard.setOctaveForMiddleC (4);

    loadButton.onClick = [this] { chooseFile(); };
    defaultButton.onClick = [this] { loadDefault(); };
    defaultButton.setTooltip ("Goes back to the exhaust pop that comes with the plugin.");
    zoomWindowButton.onClick = [this] { waveform.showWindow(); };
    zoomAllButton.onClick = [this] { waveform.showAll(); };

    followProject.onClick = [this]
    {
        if (followProject.getToggleState())
            return;

        // Take over from the tempo that was in use, so that nothing changes until the knob is moved.
        auto* own = state.getParameter (id::bpm);
        own->beginChangeGesture();
        own->setValueNotifyingHost (own->convertTo0to1 ((float) processor.getProjectBpm()));
        own->endChangeGesture();
    };

    for (auto* c : std::initializer_list<juce::Component*> {
             &backdrop, &eyes, &gauge, &chain, &fire, &sampleName, &loadButton, &defaultButton, &zoomWindowButton, &zoomAllButton, &waveform, &keyboard,
             &source, &mode, &frequency, &division, &feel, &multiply, &ownBpm, &projectBpm, &followProject, &gridLock, &tune, &fine, &start, &length, &fade, &formant, &reverse,
             &voiceMode, &glideMode, &glideTime, &bendRange, &mpe, &vibRate, &vibDepth, &vibFade, &wheelDepth,
             &attack, &decay, &sustain, &release, &velocity, &gain })
        addAndMakeVisible (c);

    processor.addChangeListener (this);
    changeListenerCallback (nullptr);
    timerCallback();
    startTimerHz (30);
}

MainPanel::~MainPanel()
{
    processor.removeChangeListener (this);
}

void MainPanel::changeListenerCallback (juce::ChangeBroadcaster*)
{
    sampleName.setText (processor.getSampleName(), juce::dontSendNotification);
    waveform.sampleChanged();
}

void MainPanel::timerCallback()
{
    const decor::Engine engine { processor.getOutputLevel(), processor.getEngine().getCurrentFrequency() };
    const auto isSynced = (FrequencySource) (int) *state.getRawParameterValue (id::source) == FrequencySource::sync;

    gauge.update (engine, isSynced ? juce::String (processor.getTempo().bpm, 1) + " BPM" : juce::String());
    eyes.update (engine);
    chain.update (engine);
    fire.update (engine);
    updateControls();
}

void MainPanel::updateControls()
{
    const auto chosen = [this] (const char* paramID) { return (int) *state.getRawParameterValue (paramID); };
    const auto from = (FrequencySource) chosen (id::source);
    const auto sync = from == FrequencySource::sync;

    // The tempo controls take the place of the other ones.
    for (auto* c : std::initializer_list<juce::Component*> { &division, &feel, &multiply, &followProject, &gridLock })
        c->setVisible (sync);

    const auto follows = chosen (id::projectBpm) == 1;
    ownBpm.setVisible (sync && ! follows);
    projectBpm.setVisible (sync && follows);
    projectBpm.slider.setValue (processor.getProjectBpm(), juce::dontSendNotification);

    for (auto* c : { &frequency, &tune, &fine })
        c->setVisible (! sync);

    frequency.setEnabled (from == FrequencySource::manual);
    tune.setEnabled (from == FrequencySource::note);
    fine.setEnabled (from == FrequencySource::note);
    formant.setEnabled ((uc::ChopMode) chosen (id::mode) != uc::ChopMode::fit);
    glideTime.setEnabled ((uc::GlideMode) chosen (id::glideMode) != uc::GlideMode::off);
}

void MainPanel::chooseFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose a sample", juce::File(), processor.getSupportedFiles());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& c)
                          {
                              if (c.getResult() != juce::File())
                                  load (c.getResult());
                          });
}

void MainPanel::NamePlate::paint (juce::Graphics& g)
{
    theme::drawField (g, getLocalBounds().toFloat().reduced (1.0f));
    juce::Label::paint (g);
}

void MainPanel::load (const juce::File& file)
{
    if (const auto result = processor.loadSample (file); result.failed())
        sampleName.setText (result.getErrorMessage(), juce::dontSendNotification);
    else
        processor.updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged (true));
}

void MainPanel::loadDefault()
{
    processor.loadBuiltInSample();
    processor.updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged (true));
}

void MainPanel::resized()
{
    backdrop.setBounds (getLocalBounds());
    chain.setBounds (layout::chain);
    waveform.setBounds (layout::screen);
    keyboard.setBounds (layout::keyboard);
    keyboard.setKeyWidth ((float) keyboard.getWidth() / 63.0f); // The white keys in the range.

    const auto gaugeSize = juce::roundToInt (layout::gaugeRadius * 2.0f);
    gauge.setBounds (juce::Rectangle<int> (gaugeSize, gaugeSize).withCentre (layout::gaugeCentre.toInt()));
    eyes.setBounds (juce::Rectangle<int> (100, 60).withCentre (layout::skullCentre.toInt().translated (0, 8)));
    fire.setBounds (layout::pipes.withLeft ((int) layout::pipeEnds[0] - 2).withRight (getWidth()));

    auto buttons = juce::Rectangle<int> (16, 167, 584, 32);
    loadButton.setBounds (buttons.removeFromLeft (112));
    buttons.removeFromLeft (4);
    defaultButton.setBounds (buttons.removeFromLeft (112));
    buttons.removeFromLeft (4);
    sampleName.setBounds (buttons.removeFromLeft (182).withTrimmedBottom (2));
    buttons.removeFromLeft (4);
    zoomWindowButton.setBounds (buttons.removeFromLeft (92));
    buttons.removeFromLeft (4);
    zoomAllButton.setBounds (buttons);

    const auto getInside = [] (juce::Rectangle<int> section) { return section.reduced (18, 8).withTrimmedTop (12); };

    const auto stack = [] (juce::Rectangle<int> box, juce::Component& top, juce::Component& bottom)
    {
        top.setBounds (box.removeFromTop (box.getHeight() / 2));
        bottom.setBounds (box);
    };

    const auto spread = [] (juce::Rectangle<int> box, std::initializer_list<juce::Component*> knobs)
    {
        const auto width = box.getWidth() / (int) knobs.size();

        for (auto* k : knobs)
            k->setBounds (box.removeFromLeft (width).reduced (1, 0));
    };

    auto repeat = getInside (layout::repeat);
    stack (repeat.removeFromLeft (120), source, mode);
    repeat.removeFromLeft (8);
    spread (repeat, { &frequency, &tune, &fine });

    auto syncOptions = repeat.removeFromRight (124);
    feel.setBounds (syncOptions.removeFromTop (45));
    followProject.setBounds (syncOptions.removeFromTop (25));
    gridLock.setBounds (syncOptions.removeFromTop (25));
    repeat.removeFromRight (6);
    spread (repeat, { &division, &multiply, &ownBpm });
    projectBpm.setBounds (ownBpm.getBounds());

    auto window = getInside (layout::window);
    reverse.setBounds (window.removeFromRight (86).withSizeKeepingCentre (86, 28));
    spread (window, { &start, &length, &fade, &formant });

    auto play = getInside (layout::play);
    auto modes = play.removeFromLeft (100);
    stack (modes, voiceMode, glideMode);
    play.removeFromLeft (6);
    mpe.setBounds (play.removeFromRight (56).withSizeKeepingCentre (56, 28));
    spread (play, { &glideTime, &bendRange });

    spread (getInside (layout::vibrato), { &vibRate, &vibDepth, &vibFade, &wheelDepth });
    spread (getInside (layout::level), { &attack, &decay, &sustain, &release, &velocity, &gain });
}

//==============================================================================
UltraChopperEditor::UltraChopperEditor (UltraChopperProcessor& p) : AudioProcessorEditor (p), panel (p)
{
    setLookAndFeel (&lookAndFeel);
    addAndMakeVisible (panel);

    setResizable (true, true);
    setResizeLimits (MainPanel::baseWidth * 7 / 10, MainPanel::baseHeight * 7 / 10, MainPanel::baseWidth * 2, MainPanel::baseHeight * 2);
    getConstrainer()->setFixedAspectRatio ((double) MainPanel::baseWidth / MainPanel::baseHeight);

    // Full size if the screen has room for it, leaving some for the window of the host.
    auto scale = 1.0;

    if (const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
        scale = juce::jlimit (0.7, 1.0, display->userBounds.getHeight() * 0.85 / MainPanel::baseHeight);

    setSize (juce::roundToInt (MainPanel::baseWidth * scale), juce::roundToInt (MainPanel::baseHeight * scale));
}

UltraChopperEditor::~UltraChopperEditor()
{
    setLookAndFeel (nullptr);
}

void UltraChopperEditor::resized()
{
    panel.setBounds (0, 0, MainPanel::baseWidth, MainPanel::baseHeight);
    panel.setTransform (juce::AffineTransform::scale ((float) getWidth() / MainPanel::baseWidth,
                                                      (float) getHeight() / MainPanel::baseHeight));
}

void UltraChopperEditor::paintOverChildren (juce::Graphics& g)
{
    if (isDragging)
    {
        g.setColour (theme::orange);
        g.drawRect (getLocalBounds(), 4);
    }
}

void UltraChopperEditor::setDragging (bool shouldBeDragging)
{
    isDragging = shouldBeDragging;
    repaint();
}

void UltraChopperEditor::filesDropped (const juce::StringArray& files, int, int)
{
    setDragging (false);
    panel.load (juce::File (files[0]));
}
