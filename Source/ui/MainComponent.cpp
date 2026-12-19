#include "MainComponent.h"

#include "machine/MidiFileIo.h"
#include "machine/MpcProgram.h"
#include "push2/Push2Protocol.h"

#include <BinaryData.h>

MainComponent::MainComponent()
{
    setAudioChannels (2, 2);

    status.setFont (MBStudioLookAndFeel::titleFont (15.0f));
    status.setColour (juce::Label::textColourId, juce::Colour (0xff9b9da2));
    status.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (status);

    mpc.onSetup = [this] { audioButton.triggerClick(); };

    // quello che si batte esce anche sul MIDI, canale 16 come i suoni di
    // batteria della macchina vera
    mpc.onPadPlayed = [this] (int note, int velocity)
    {
        sendMidiOut (velocity > 0 ? juce::MidiMessage::noteOn (16, note, (juce::uint8) velocity)
                                  : juce::MidiMessage::noteOff (16, note));
    };

    audioButton.onClick = [this]
    {
        auto selector = std::make_unique<juce::AudioDeviceSelectorComponent> (
            deviceManager, 1, 2, 1, 2,
            true,    // gli ingressi MIDI: tastiere e pad di fuori
            true,    // l'uscita MIDI: le macchine da far suonare
            true, false);
        selector->setSize (500, 520);

        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (selector.release());
        o.dialogTitle = "SCHEDA AUDIO E MIDI";
        o.dialogBackgroundColour = juce::Colour (0xff0a0a0b);
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = false;
        o.launchAsync();
    };
    addAndMakeVisible (audioButton);

    bankButton.onClick = [this] { mpc.setBankGroup (mpc.bankGroup() == 0 ? 1 : 0); };
    addAndMakeVisible (bankButton);

    oscButton.onClick = [this] { showOscSettings(); };
    addAndMakeVisible (oscButton);

    loadButton.onClick = [this] { loadOntoSelected(); };
    addAndMakeVisible (loadButton);

    sceneButton.onClick = [this]
    {
        juce::PopupMenu m;
        m.addItem (1, lang::t ("SALVA SCENA"));
        m.addItem (2, lang::t ("APRI SCENA"));
        m.addSeparator();
        m.addItem (3, lang::t ("IN LIBRERIA"));
        m.addItem (4, lang::t ("LIBRERIA"));
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (sceneButton),
                         [this] (int choice)
        {
            if (choice == 1) askSceneName();
            if (choice == 2) chooseSceneToOpen();
            if (choice == 3) putSelectedInLibrary();
            if (choice == 4) browseLibrary();
        });
    };
    addAndMakeVisible (sceneButton);

    langButton.onClick = [this] { cycleLanguage(); };
    addAndMakeVisible (langButton);

    chopButton.onClick = [this] { chooseFileToChop(); };
    addAndMakeVisible (chopButton);

    cleanButton.onClick = [this]
    {
        juce::PopupMenu m;
        m.addItem (1, lang::t ("PULISCI AI"));
        m.addItem (2, lang::t ("PULISCI MP3"));
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (cleanButton),
                         [this] (int choice)
        {
            if (choice == 1) runClean (cleaner::Preset::ai);
            if (choice == 2) runClean (cleaner::Preset::mp3);
        });
    };
    addAndMakeVisible (cleanButton);

    mpc.onChopRequested = [this] { chooseFileToChop(); };
    mpc.onCleanRequested = [this] (cleaner::Preset p) { runClean (p); };
    mpc.onFillRequested = [this] { chooseFileToFill(); };
    mpc.onSaveScene = [this] { askSceneName(); };
    mpc.onOpenScene = [this] { chooseSceneToOpen(); };
    mpc.onToLibrary = [this] { putSelectedInLibrary(); };
    mpc.onBrowseLibrary = [this] { browseLibrary(); };

    mpc.onOpenMidi = [this]
    {
        chooser = std::make_unique<juce::FileChooser> (
            lang::t ("APRI MIDI"),
            juce::File::getSpecialLocation (juce::File::userMusicDirectory), "*.mid;*.midi");

        chooser->launchAsync (juce::FileBrowserComponent::openMode
                                  | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
        {
            const auto file = fc.getResult();
            if (file == juce::File())
                return;

            const auto result = midifile::import (file, mpc);
            mpc.setMessageFromOutside (result.ok()
                                           ? juce::String (result.notes) + " " + lang::t ("COLPI")
                                           : result.error);
            refreshSurfaces();
            repaint();
        });
    };

    mpc.onSaveMidi = [this]
    {
        auto folder = library::root();
        folder.createDirectory();

        chooser = std::make_unique<juce::FileChooser> (
            lang::t ("SALVA MIDI"),
            folder.getChildFile ("sequenza.mid"), "*.mid");

        chooser->launchAsync (juce::FileBrowserComponent::saveMode
                                  | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this] (const juce::FileChooser& fc)
        {
            const auto file = fc.getResult();
            if (file == juce::File())
                return;

            mpc.setMessageFromOutside (midifile::exportSequence (file, mpc)
                                           ? "SALVATO" : "NON CI RIESCO");
        });
    };

    mpc.onChanged = [this]
    {
        // il puntatore sicuro va preso qui nel corpo: dentro la cattura di una
        // lambda annidata il compilatore di Windows prende il "this" sbagliato
        juce::Component::SafePointer<MainComponent> safe (this);
        juce::MessageManager::callAsync ([safe]
        {
            if (safe != nullptr)
            {
                safe->refreshSurfaces();
                safe->repaint();
            }
        });
    };

    auto face = juce::Typeface::createSystemTypefaceFor (BinaryData::BebasNeueRegular_ttf,
                                                         BinaryData::BebasNeueRegular_ttfSize);
    push = std::make_unique<Push2Panel> (face);
    push->onPadDown = [this] (machine::PadRef p, int velocity) { mpc.padDown (p, velocity); };
    push->onPadUp   = [this] (machine::PadRef p)               { mpc.padUp (p); };
    push->onCommand = [this] (const control::Control& c, bool down) { mpc.command (c, down); };
    push->onEncoder = [this] (const control::Control& c, int steps) { mpc.encoder (c, steps); };
    push->onBankGroupChanged = [this] (int g) { mpc.setBankGroup (g); };
    push->onTouchStrip = [this] (float position) { mpc.setMasterGain (position); };

    loadLanguage();

    // si ascoltano tutti gli ingressi MIDI accesi nella finestra della scheda
    deviceManager.addMidiInputDeviceCallback ({}, this);

    startOsc();
    retranslate();
    refreshSurfaces();

    setSize (1100, 700);
    startTimerHz (20);
}

MainComponent::~MainComponent()
{
    stopTimer();
    mpc.onChanged = nullptr;
    push = nullptr;
    osc = nullptr;
    shutdownAudio();
}

//==============================================================================
void MainComponent::prepareToPlay (int samplesPerBlockExpected, double sampleRate)
{
    mpc.prepare (sampleRate);

    // la memoria per l'ascolto dell'ingresso si prende adesso: nel filo
    // dell'audio non si alloca
    inputMix.setSize (2, juce::jmax (64, samplesPerBlockExpected), false, true, true);
}

void MainComponent::getNextAudioBlock (const juce::AudioSourceChannelInfo& info)
{
    if (info.buffer == nullptr || info.numSamples <= 0)
        return;

    // una finestra sul pezzo di buffer che tocca a noi, senza copiare niente
    juce::AudioBuffer<float> view (info.buffer->getArrayOfWritePointers(),
                                   info.buffer->getNumChannels(),
                                   info.startSample, info.numSamples);

    // Qui dentro arriva quello che entra dalla scheda: lo guarda prima il
    // registratore, perche' subito dopo la macchina ci scrive sopra il suono
    // dei pad. Se l'ascolto e' acceso l'ingresso resta nel buffer e si sente,
    // altrimenti sparisce.
    auto& recorder = mpc.recorder();
    recorder.processInput (view.getArrayOfReadPointers(), view.getNumChannels(), view.getNumSamples());

    if (recorder.monitoring())
    {
        inputMix.makeCopyOf (view, true);
        mpc.process (view);

        for (int ch = 0; ch < view.getNumChannels(); ++ch)
            view.addFrom (ch, 0, inputMix, juce::jmin (ch, inputMix.getNumChannels() - 1),
                          0, view.getNumSamples(), 0.7f);
        return;
    }

    mpc.process (view);
}

void MainComponent::releaseResources() {}

//==============================================================================
juce::File MainComponent::languageFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("Old Machine Rebirth")
               .getChildFile ("lingua.txt");
}

void MainComponent::loadLanguage()
{
    const auto saved = languageFile().loadFileAsString().trim().toUpperCase();
    if (saved == "UK")      lang::set (lang::Language::english);
    else if (saved == "FR") lang::set (lang::Language::francais);
    else                    lang::set (lang::Language::italiano);
}

void MainComponent::cycleLanguage()
{
    switch (lang::current())
    {
        case lang::Language::italiano: lang::set (lang::Language::english);  break;
        case lang::Language::english:  lang::set (lang::Language::francais); break;
        default:                       lang::set (lang::Language::italiano); break;
    }

    const auto file = languageFile();
    file.getParentDirectory().createDirectory();
    file.replaceWithText (lang::name (lang::current()));

    retranslate();
    refreshSurfaces();
    repaint();
}

void MainComponent::retranslate()
{
    langButton.setButtonText (lang::name (lang::current()));
    audioButton.setButtonText (lang::t ("AUDIO"));
    oscButton.setButtonText ("OSC");
    loadButton.setButtonText (lang::t ("CARICA"));
    chopButton.setButtonText (lang::t ("SPACCA"));
    cleanButton.setButtonText (lang::t ("PULISCI"));
    sceneButton.setButtonText (lang::t ("SCENA"));
}

juce::File MainComponent::oscSettingsFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("Old Machine Rebirth")
               .getChildFile ("osc.txt");
}

void MainComponent::startOsc()
{
    // host, porta di ascolto, porta di risposta: una riga, separati da spazio
    juce::String host = "127.0.0.1";
    int in = 9000, out = 9001;

    if (auto text = oscSettingsFile().loadFileAsString(); text.isNotEmpty())
    {
        auto parts = juce::StringArray::fromTokens (text.trim(), " ", "");
        if (parts.size() >= 1 && parts[0].isNotEmpty()) host = parts[0];
        if (parts.size() >= 2) in = parts[1].getIntValue();
        if (parts.size() >= 3) out = parts[2].getIntValue();
    }

    osc = std::make_unique<OscSurface>();
    osc->onPadDown = [this] (machine::PadRef p, int velocity) { mpc.padDown (p, velocity); };
    osc->onPadUp   = [this] (machine::PadRef p)               { mpc.padUp (p); };
    osc->onCommand = [this] (const control::Control& c, bool down) { mpc.command (c, down); };
    osc->onEncoder = [this] (const control::Control& c, int steps) { mpc.encoder (c, steps); };
    osc->start (in, host, out);

    refreshSurfaces();
}

void MainComponent::showOscSettings()
{
    auto* w = new juce::AlertWindow ("OSC", "Dove manda e dove ascolta la macchina. "
                                            "Con l'iPhone che fa da access point, metti qui l'indirizzo del telefono.",
                                     juce::MessageBoxIconType::NoIcon);
    juce::String host = "127.0.0.1", in = "9000", out = "9001";
    if (auto text = oscSettingsFile().loadFileAsString(); text.isNotEmpty())
    {
        auto parts = juce::StringArray::fromTokens (text.trim(), " ", "");
        if (parts.size() >= 1) host = parts[0];
        if (parts.size() >= 2) in = parts[1];
        if (parts.size() >= 3) out = parts[2];
    }

    w->addTextEditor ("host", host, "INDIRIZZO A CUI RISPONDERE");
    w->addTextEditor ("in", in, "PORTA DI ASCOLTO");
    w->addTextEditor ("out", out, "PORTA DI RISPOSTA");
    w->addButton ("SALVA", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("LASCIA", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w] (int result)
    {
        if (result == 1)
        {
            const auto line = w->getTextEditorContents ("host").trim() + " "
                            + w->getTextEditorContents ("in").trim() + " "
                            + w->getTextEditorContents ("out").trim();
            oscSettingsFile().getParentDirectory().createDirectory();
            oscSettingsFile().replaceWithText (line);
            startOsc();
        }
        delete w;
    }), false);
}

void MainComponent::refreshWave()
{
    if (push == nullptr)
        return;

    const auto markers = mpc.waveMarkers();

    if (! markers.show)
    {
        if (! wavePeaks.isEmpty())
        {
            wavePeaks = {};
            wavePad = -1;
            push->setWave ({});
        }
        return;
    }

    const auto& drum = mpc.engine().drum (markers.drumIndex);
    const int length = drum.sample.getNumSamples();

    if (markers.drumIndex != wavePad || markers.sampleVersion != waveVersion
            || length != waveLength)
    {
        wavePeaks = mbstudio::computePeaks (mpc.engine().copyOf (markers.drumIndex), 900);
        wavePad = markers.drumIndex;
        waveVersion = markers.sampleVersion;
        waveLength = length;
    }

    auto view = wavePeaks;
    view.startFraction = markers.startFraction;
    view.endFraction = markers.endFraction;
    view.slices = markers.slices;
    view.playFraction = markers.playFraction;
    view.colour = sound::colourSelected (markers.kind);
    view.caption = markers.caption;

    push->setWave (std::move (view));
}

//==============================================================================
void MainComponent::refreshLights()
{
    for (int bank = 0; bank < machine::numBanks; ++bank)
        for (int pad = 1; pad <= machine::padsPerBank; ++pad)
        {
            const machine::PadRef p { bank, pad };
            const auto light = mpc.lightFor (p);

            if (push != nullptr)
                push->setPadLight (p, light, mpc.kindFor (p));

            if (osc != nullptr)
            {
                const char* name = "empty";
                switch (light)
                {
                    case machine::PadLight::off:      name = "off"; break;
                    case machine::PadLight::empty:    name = "empty"; break;
                    case machine::PadLight::loaded:   name = "loaded"; break;
                    case machine::PadLight::selected: name = "selected"; break;
                    case machine::PadLight::playing:  name = "playing"; break;
                    case machine::PadLight::muted:    name = "muted"; break;
                }
                osc->sendPadLight (p, name);
            }
        }

    for (const auto& b : control::buttons())
    {
        const auto lamp = mpc.lampFor (b);
        const bool bright = lamp.state == machine::Machine::Lamp::acceso
                                || lamp.state == machine::Machine::Lamp::lampeggia;
        const bool blink = lamp.state == machine::Machine::Lamp::lampeggia;

        int value = 0;
        if (b.rgb)
            value = lamp.state == machine::Machine::Lamp::spento
                        ? 0 : Push2Panel::paletteIndexForButton (lamp.colour, bright);
        else
            value = lamp.state == machine::Machine::Lamp::spento ? 0 : (bright ? 127 : 24);

        if (push != nullptr)
            push->setButtonLight (b.number, value, blink);
        if (osc != nullptr)
            osc->sendButtonLight (b.number, b.rgb ? (bright ? 127 : 0) : value);
    }
}

void MainComponent::refreshSurfaces()
{
    if (push != nullptr)
        push->setBankGroup (mpc.bankGroup());

    refreshLights();
    refreshWave();

    const auto lines = mpc.screenLines();
    if (push != nullptr)
        push->setScreenLines (lines);
    if (osc != nullptr)
        osc->sendScreen (lines);

    bankButton.setButtonText (lang::phrase (mpc.bankGroup() == 0 ? "BANCHI A-B" : "BANCHI C-D"));
}

void MainComponent::timerCallback()
{
    juce::String t;
    if (push != nullptr && push->isConnected())
        t << "PUSH 2 " << push->portDescription() << "    ";
    else
        t << lang::t ("PUSH 2 NON COLLEGATO") << "    ";

    if (osc != nullptr)
        t << osc->description() << "    ";

    if (auto* dev = deviceManager.getCurrentAudioDevice())
        t << dev->getName().toUpperCase() << "  "
          << juce::String (dev->getCurrentSampleRate() / 1000.0, 1) << " KHZ";
    else
        t << lang::t ("NESSUNA SCHEDA AUDIO");

    t << "    " << lang::t ("VOCI") << " " << mpc.engine().activeVoices() << "/" << SampleEngine::numVoices;

    mpc.checkRecorder();

    // il segno che corre sull'onda si muove da solo mentre il campione suona,
    // quindi l'onda va rinfrescata col tempo e non solo quando cambia qualcosa
    refreshWave();

    const auto work = busyMessage();
    if (work.isNotEmpty())
        t << "    " << lang::phrase (work);

    status.setText (t, juce::dontSendNotification);
}

//==============================================================================
void MainComponent::loadOntoSelected()
{
    const auto target = mpc.selectedPad();

    chooser = std::make_unique<juce::FileChooser> (
        "Scegli un suono o un programma per il pad "
            + machine::bankName (target.bank) + juce::String (target.pad),
        juce::File::getSpecialLocation (juce::File::userMusicDirectory),
        "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.xpm;*.pgm;*.PGM;*.snd;*.SND");

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, target] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (file == juce::File())
            return;

        // un programma porta con se' tutto il kit, un suono va sul pad scelto
        if (file.hasFileExtension ("xpm;pgm"))
            loadProgram (file);
        else if (mpc.engine().loadFile (machine::drumIndex (target), file))
            refreshSurfaces();

        repaint();
    });
}

void MainComponent::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m)
{
    // Le note arrivano col conto del Push (36 in basso a sinistra, 99 in alto
    // a destra): cosi' un altro controller a griglia suona i pad senza
    // bisogno di configurare niente.
    if (! m.isNoteOnOrOff())
        return;

    const auto position = push2::padPosition (m.getNoteNumber());
    if (! position)
        return;

    const auto pad = machine::padForCell (position->first, position->second, mpc.bankGroup());

    // il MIDI arriva da un filo suo: la macchina si tocca dal filo dei messaggi
    const bool on = m.isNoteOn() && m.getVelocity() > 0;
    const int velocity = (int) m.getVelocity();
    juce::Component::SafePointer<MainComponent> safe (this);

    juce::MessageManager::callAsync ([safe, pad, on, velocity]
    {
        if (safe == nullptr)
            return;

        if (on)
            safe->mpc.padDown (pad, velocity);
        else
            safe->mpc.padUp (pad);

        safe->refreshSurfaces();
        safe->repaint();
    });
}

void MainComponent::sendMidiOut (const juce::MidiMessage& m)
{
    if (auto* out = deviceManager.getDefaultMidiOutput())
        out->sendMessageNow (m);
}

void MainComponent::setBusy (juce::String text)
{
    const juce::ScopedLock sl (busyLock);
    busy = std::move (text);
}

juce::String MainComponent::busyMessage() const
{
    const juce::ScopedLock sl (busyLock);
    return busy;
}

void MainComponent::chooseFileToChop()
{
    chooser = std::make_unique<juce::FileChooser> (
        "Scegli il brano da spaccare in fette",
        juce::File::getSpecialLocation (juce::File::userMusicDirectory),
        "*.wav;*.aif;*.aiff;*.flac;*.mp3");

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (file != juce::File())
            runChop (file);
    });
}

void MainComponent::chooseFileToFill()
{
    chooser = std::make_unique<juce::FileChooser> (
        lang::t ("RIEMPI") + ": " + lang::t ("CARICA"),
        juce::File::getSpecialLocation (juce::File::userMusicDirectory),
        "*.wav;*.aif;*.aiff;*.flac;*.mp3");

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (file == juce::File())
            return;

        // il file lungo va prima sul pad scelto, poi si taglia da li'
        if (mpc.engine().loadFile (mpc.selectedDrumIndex(), file))
            mpc.fillFromSelected();

        refreshSurfaces();
        repaint();
    });
}

void MainComponent::askSceneName()
{
    prompt = std::make_unique<juce::AlertWindow> (lang::t ("SALVA SCENA"), "", juce::MessageBoxIconType::NoIcon);
    prompt->setLookAndFeel (&getLookAndFeel());
    prompt->addTextEditor ("nome", juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M"));
    prompt->addButton (lang::t ("SALVA SCENA"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    prompt->addButton (lang::t ("ANNULLA"), 0, juce::KeyPress (juce::KeyPress::escapeKey));

    prompt->enterModalState (true, juce::ModalCallbackFunction::create (
        [safe = juce::Component::SafePointer<MainComponent> (this)] (int result)
    {
        if (safe == nullptr)
            return;

        const auto name = safe->prompt != nullptr ? safe->prompt->getTextEditorContents ("nome")
                                                  : juce::String();
        safe->prompt.reset();

        if (result == 1 && name.trim().isNotEmpty())
            safe->saveSceneAs (name.trim());
    }), false);
}

void MainComponent::saveSceneAs (const juce::String& name)
{
    juce::String error;
    const auto folder = library::sceneFolder (name);

    if (library::saveScene (folder, mpc, error))
        mpc.setMessageFromOutside ("SCENA SALVATA");
    else
        mpc.setMessageFromOutside (error.isNotEmpty() ? error : juce::String ("NON CI RIESCO"));

    refreshSurfaces();
    repaint();
}

void MainComponent::chooseSceneToOpen()
{
    chooser = std::make_unique<juce::FileChooser> (lang::t ("APRI SCENA"), library::scenesFolder());

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectDirectories,
                          [this] (const juce::FileChooser& fc)
    {
        const auto folder = fc.getResult();
        if (folder == juce::File() || ! folder.isDirectory())
            return;

        juce::String error;
        if (library::loadScene (folder, mpc, error))
            mpc.setMessageFromOutside ("SCENA APERTA");
        else
            mpc.setMessageFromOutside (error.isNotEmpty() ? error : juce::String ("NON CI RIESCO"));

        refreshSurfaces();
        repaint();
    });
}

void MainComponent::putSelectedInLibrary()
{
    const int index = mpc.selectedDrumIndex();
    const auto& d = mpc.engine().drum (index);
    if (! d.loaded())
    {
        mpc.setMessageFromOutside ("PAD VUOTO");
        return;
    }

    const auto written = library::addToLibrary (library::samplesFolder(), d.name,
                                                mpc.engine().copyOf (index), d.sourceRate);

    mpc.setMessageFromOutside (written != juce::File() ? "SALVATO IN LIBRERIA" : "NON CI RIESCO");
    refreshSurfaces();
}

void MainComponent::browseLibrary()
{
    chooser = std::make_unique<juce::FileChooser> (lang::t ("LIBRERIA"), library::samplesFolder(),
                                                   "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.xpm;*.pgm;*.PGM;*.snd;*.SND");

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (file == juce::File())
            return;

        if (file.hasFileExtension ("xpm;pgm"))
            loadProgram (file);
        else if (mpc.engine().loadFile (mpc.selectedDrumIndex(), file))
            mpc.setMessageFromOutside (file.getFileNameWithoutExtension().toUpperCase());

        refreshSurfaces();
        repaint();
    });
}

void MainComponent::runChop (const juce::File& file)
{
    if (busyMessage().isNotEmpty())
        return;

    setBusy ("ANALIZZO IL BRANO");

    pool.addJob ([this, file, safe = juce::Component::SafePointer<MainComponent> (this)]
    {
        auto result = chopper::chop (file, 60, [this] (double fraction, juce::String step)
        {
            setBusy (step.toUpperCase() + " " + juce::String (juce::roundToInt (fraction * 100.0)) + "%");
        });

        juce::MessageManager::callAsync ([safe, result = std::move (result)]
        {
            if (safe == nullptr)
                return;

            safe->setBusy ({});

            if (! result.ok())
            {
                safe->setBusy (result.error.isNotEmpty() ? result.error : juce::String ("NIENTE DA SPACCARE"));
                return;
            }

            safe->mpc.placeSlices (result.slices);
            safe->setBusy (juce::String (juce::roundToInt (result.bpm)) + " BPM"
                               + (result.key.isNotEmpty() ? "  " + result.key.toUpperCase() : juce::String()));
            safe->refreshSurfaces();
            safe->repaint();
        });
    });
}

void MainComponent::runClean (cleaner::Preset preset)
{
    if (busyMessage().isNotEmpty())
        return;

    const int index = mpc.selectedDrumIndex();
    auto sample = mpc.engine().copyOf (index);
    if (sample.getNumSamples() <= 0)
    {
        setBusy ("PAD VUOTO");
        return;
    }

    const double sourceRate = mpc.engine().drum (index).sourceRate;
    setBusy ("PULISCO " + cleaner::presetName (preset));

    pool.addJob ([this, index, sourceRate, preset, sample = std::move (sample),
                  safe = juce::Component::SafePointer<MainComponent> (this)]() mutable
    {
        auto cleaned = std::move (sample);
        const bool done = cleaner::clean (cleaned, sourceRate, preset);

        juce::MessageManager::callAsync ([safe, index, sourceRate, preset, done,
                                          cleaned = std::move (cleaned)]
        {
            if (safe == nullptr)
                return;

            safe->setBusy ({});
            if (done)
                safe->mpc.applyCleanedSample (index, cleaned, sourceRate, cleaner::presetName (preset));

            safe->refreshSurfaces();
            safe->repaint();
        });
    });
}

bool MainComponent::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& name : files)
    {
        const juce::File f (name);

        // i suoni, i programmi della macchina vera, e le cartelle: un kit si
        // trascina dentro tutto intero
        if (f.isDirectory() || f.hasFileExtension ("wav;aif;aiff;flac;mp3;ogg;xpm;pgm;snd;mid;midi"))
            return true;
    }

    return false;
}

void MainComponent::filesDropped (const juce::StringArray& files, int x, int y)
{
    // Il suono va sul pad sotto il dito; se si lascia fuori dalla griglia, su
    // quello scelto. Piu' file di seguito riempiono i pad uno dopo l'altro.
    auto target = padAt ({ x, y }).value_or (mpc.selectedPad());

    for (const auto& name : files)
        loadDropped (juce::File (name), target);

    refreshSurfaces();
    repaint();
}

void MainComponent::loadDropped (const juce::File& file, machine::PadRef& target)
{
    if (file.isDirectory())
    {
        loadFolder (file, target);
        return;
    }

    if (! file.existsAsFile())
        return;

    if (file.hasFileExtension ("xpm;pgm"))
    {
        loadProgram (file);
        return;
    }

    if (file.hasFileExtension ("mid;midi"))
    {
        const auto result = midifile::import (file, mpc);

        mpc.setMessageFromOutside (result.ok()
                                       ? juce::String (result.notes) + " " + lang::t ("COLPI")
                                             + "  " + juce::String (result.bars) + " "
                                             + lang::t ("BATTUTE")
                                       : result.error);
        return;
    }

    const int index = machine::drumIndex (target);

    if (file.hasFileExtension ("snd"))
    {
        // i campioni delle macchine vecchie non li legge il lettore audio
        juce::AudioBuffer<float> buffer;
        double rate = 44100.0;
        if (mpc::readSnd (file, buffer, rate))
            mpc.engine().loadBuffer (index, file.getFileNameWithoutExtension(), buffer, rate);
    }
    else
    {
        mpc.engine().loadFile (index, file);
    }

    if (index + 1 < machine::numDrums)
        target = machine::drumAt (index + 1);
}

void MainComponent::loadFolder (const juce::File& folder, machine::PadRef& target)
{
    // Una cartella: se dentro c'e' un programma si carica quello, perche' sa
    // dove va ogni suono. Se no si mettono i wav sui pad in ordine di nome.
    for (const auto& entry : juce::RangedDirectoryIterator (folder, false, "*.xpm;*.pgm;*.PGM"))
    {
        loadProgram (entry.getFile());
        return;
    }

    juce::Array<juce::File> sounds;
    for (const auto& entry : juce::RangedDirectoryIterator (folder, false,
                                                            "*.wav;*.WAV;*.aif;*.aiff;*.flac;*.snd;*.SND"))
        sounds.add (entry.getFile());

    sounds.sort();

    for (const auto& file : sounds)
    {
        const int index = machine::drumIndex (target);
        mpc.engine().loadFile (index, file);

        if (index + 1 >= machine::numDrums)
            break;

        target = machine::drumAt (index + 1);
    }

    mpc.setMessageFromOutside (juce::String (sounds.size()) + " " + lang::t ("SUONI"));
}

void MainComponent::loadProgram (const juce::File& file)
{
    const auto result = mpc::loadProgram (file, mpc);

    if (! result.ok())
    {
        mpc.setMessageFromOutside (result.error.isNotEmpty() ? result.error
                                                             : juce::String ("NON CI RIESCO"));
        return;
    }

    // si dice com'e' andata: il nome del kit, quanti pad, e i primi nomi che
    // non si sono trovati, perche' sapere quale manca serve a trovarlo
    juce::String message;
    message << result.programName.toUpperCase() << "  " << result.padsLoaded << " PAD";

    if (! result.missing.isEmpty())
    {
        message << "  " << result.missing.size() << " " << lang::t ("MANCANTI") << ": "
                << result.missing[0];

        if (result.missing.size() > 1)
            message << "...";
    }

    mpc.setMessageFromOutside (message);
    refreshSurfaces();
    repaint();
}

//==============================================================================
juce::Rectangle<int> MainComponent::cellBounds (int row, int column) const
{
    const int side = juce::jmin (gridArea.getWidth(), gridArea.getHeight()) / 8;
    const auto origin = gridArea.getCentre() - juce::Point<int> (side * 4, side * 4);
    return { origin.x + column * side, origin.y + row * side, side, side };
}

std::optional<machine::PadRef> MainComponent::padAt (juce::Point<int> point) const
{
    for (int row = 0; row < 8; ++row)
        for (int col = 0; col < 8; ++col)
            if (cellBounds (row, col).contains (point))
                return machine::padForCell (row, col, mpc.bankGroup());

    return std::nullopt;
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black);
    // livrea: linea in alto che ricorda lo strumento originale (crema del corpo, grigio dei pad e rosso del logo dell'MPC60)
    {
        struct Part { juce::Colour c; float weight; };
        const Part parts[] = { { juce::Colour (0xffe6dcc3), 6.f }, { juce::Colour (0xff8e8f8c), 3.f }, { juce::Colour (0xffc8202a), 1.f } };
        const float w = (float) getWidth(), h = 4.f;
        float total = 0.f, x = 0.f;
        for (const auto& pt : parts) total += pt.weight;
        for (const auto& pt : parts) { const float pw = w * pt.weight / total; g.setColour (pt.c); g.fillRect (x, 0.f, pw + 1.f, h); x += pw; }
        g.setColour (juce::Colours::black.withAlpha (.6f)); g.fillRect (0.f, h, w, 1.f);
    }
    brand.paintPrinted (g, brandArea, "REBIRTH");
    brand.paintDebossed (g, debossArea);

    // Quello che si vede sul display del Push, anche qui
    if (push != nullptr)
    {
        const auto screen = push->lastScreen();
        g.setColour (juce::Colour (0xff050506));
        g.fillRect (screenArea);
        g.setColour (juce::Colour (0xff26282b));
        g.drawRect (screenArea, 1);
        if (screen.isValid())
            g.drawImage (screen, screenArea.reduced (1).toFloat(), juce::RectanglePlacement::centred);
    }

    for (int row = 0; row < 8; ++row)
        for (int col = 0; col < 8; ++col)
        {
            const auto p = machine::padForCell (row, col, mpc.bankGroup());
            const auto cell = cellBounds (row, col).reduced (3);
            const bool isSound = machine::isSoundPad (p);
            const auto& d = mpc.engine().drum (machine::drumIndex (p));
            const auto light = mpc.lightFor (p);

            // il colore e' quello della famiglia del suono, come sui pad del
            // Push: i blu e gli azzurri per la batteria, il verde scuro per
            // basso e accordi, i grigi per voci e giri
            const auto kind = mpc.kindFor (p);

            juce::Colour edge (0xff34363a);
            float thickness = 1.0f;

            switch (light)
            {
                case machine::PadLight::selected: edge = sound::colourSelected (kind); thickness = 1.8f; break;
                case machine::PadLight::playing:  edge = sound::colourPlaying (kind); thickness = 1.6f; break;
                case machine::PadLight::muted:    edge = juce::Colour (0xffff3b30); break;
                case machine::PadLight::loaded:   edge = sound::colour (kind); break;
                default: break;
            }

            g.setColour (juce::Colour (0xff121314));
            g.fillRoundedRectangle (cell.toFloat(), 3.0f);

            const bool filled = isSound ? d.loaded()
                                        : light != machine::PadLight::off;

            if (filled)
            {
                g.setColour (edge.withAlpha (0.16f));
                g.fillRoundedRectangle (cell.toFloat(), 3.0f);
            }

            g.setColour (edge);
            g.drawRoundedRectangle (cell.toFloat(), 3.0f, thickness);

            // sotto i suoni col loro nome di banco, sopra le sequenze: li' il
            // numero del pad non vuol dire niente, si scrive la traccia
            g.setColour (juce::Colour (0xff9b9da2));
            g.setFont (MBStudioLookAndFeel::titleFont (14.0f));

            if (isSound)
            {
                g.drawText (machine::bankName (p.bank) + juce::String (p.pad),
                            cell.reduced (5), juce::Justification::bottomLeft, false);
            }
            else
            {
                const int track = mpc.trackAt (row);
                g.drawText (machine::bankName (machine::drumAt (track).bank)
                                + juce::String (machine::drumAt (track).pad),
                            cell.reduced (5), juce::Justification::bottomLeft, false);
            }

            if (isSound && d.loaded())
            {
                g.setColour (juce::Colour (0xfff3f3f1));
                g.setFont (MBStudioLookAndFeel::titleFont (12.0f));
                g.drawText (d.name, cell.reduced (4).removeFromTop (16),
                            juce::Justification::topLeft, false);
            }
        }

    // I quattro quadranti sono quattro banchi: linea incisa fra loro
    const auto middle = cellBounds (0, 0).getUnion (cellBounds (7, 7));
    g.setColour (juce::Colour (0xff1f2023));
    g.drawVerticalLine (middle.getCentreX(), (float) middle.getY(), (float) middle.getBottom());
    g.drawHorizontalLine (middle.getCentreY(), (float) middle.getX(), (float) middle.getRight());
}

void MainComponent::resized()
{
    auto r = getLocalBounds().reduced (16);
    auto top = r.removeFromTop (40);
    audioButton.setBounds (top.removeFromRight (110).reduced (2));
    top.removeFromRight (8);
    oscButton.setBounds (top.removeFromRight (90).reduced (2));
    top.removeFromRight (8);
    loadButton.setBounds (top.removeFromRight (110).reduced (2));
    top.removeFromRight (8);
    chopButton.setBounds (top.removeFromRight (110).reduced (2));
    top.removeFromRight (8);
    cleanButton.setBounds (top.removeFromRight (110).reduced (2));
    top.removeFromRight (8);
    langButton.setBounds (top.removeFromRight (64).reduced (2));
    top.removeFromRight (8);
    sceneButton.setBounds (top.removeFromRight (100).reduced (2));
    top.removeFromRight (8);
    bankButton.setBounds (top.removeFromRight (140).reduced (2));
    brandArea = top;

    auto bottom = r.removeFromBottom (28);
    debossArea = bottom.removeFromRight (150);
    status.setBounds (bottom);

    const int screenHeight = juce::jmin (160, r.getHeight() / 4);
    screenArea = r.removeFromTop (screenHeight)
                  .withSizeKeepingCentre (juce::jmin (r.getWidth(), 960), screenHeight);
    gridArea = r.reduced (0, 10);
}

void MainComponent::mouseDown (const juce::MouseEvent& e)
{
    if (auto p = padAt (e.getPosition()))
    {
        mousePad = p;
        mpc.padDown (*p, 100);
    }
}

void MainComponent::mouseUp (const juce::MouseEvent&)
{
    if (mousePad.has_value())
    {
        mpc.padUp (*mousePad);
        mousePad.reset();
    }
}
