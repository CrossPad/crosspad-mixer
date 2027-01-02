# Mixer

Audio mixer/router — dynamic IAudioNode channels, multi-output routing

## Changelog

- **0.26.0**: `addFxTo()`: the FX bus for a sum outside the mixer
- **0.25.2**: IN: the gain under **Mic** and **Line 1/2** reads whole ("gain +24")
- **0.25.0**: `CrossPad --follow` on the computer shows this app where the CrossPad has it, also when it is opened late
- **0.24.1**: its route grid state lives in PSRAM, leaving internal RAM to WiFi
- **0.24.0**: sharp at any window size on the PC simulator (`--hires`); the simulator's inputs are on IN; MON unmutes
- **0.23.0**: sidechain ducking keyed by a channel's audio
- **0.22.1**: fix: the limiter light on OUT shows the truth
- **0.22.0**: one FX insert bus with per-channel sends
- **0.21.1**: maintenance
- **0.21.0**: channel strips side by side on IN, SOURCES and OUT
- **0.20.0**: input fader sets the channel level; gain shown under the name
- **0.19.0**: tap-only channels for song rendering
- **0.18.0**: per-channel balance on top of pan
- **0.17.0**: silent nodes metered without extra work
- **0.16.1**: maintenance
- **0.16.0**: render-only mode for offline rendering
- **0.15.1**: MIXPROF shows each node's longest pass
- **0.15.0**: finger-sized redesign with five tabs
- **0.14.5**: maintenance
- **0.14.4**: maintenance
- **0.14.3**: maintenance
- **0.14.2**: faster rendering
- **0.14.1**: maintenance
- **0.14.0**: audio engine rework merged with the per-output desk
- **0.13.0**: OUT shows each speaker and jack at its hardware level
- **0.12.0**: fix: desk files from older versions load correctly
- **0.11.1**: fix: Mic and Line inputs keep their routing
- **0.11.0**: channels reload by name wherever they now sit
- **0.10.0**: input pairs and silent-channel handling combined
- **0.9.1**: smaller firmware image for desk save and load
- **0.9.0**: IN lists USB in, In 1/2, In 3/4 and Mic
- **0.8.1**: silent channels are skipped
- **0.8.0**: input pairs; Source switch for shared line inputs
- **0.7.2**: faster rendering of silent channels
- **0.7.1**: smaller firmware image for desk save and load
- **0.7.0**: chosen channels can be tapped as the mix has them
- **0.6.0**: PRESETS: save and load the whole desk on the card
- **0.5.0**: MONITOR on every input
- **0.4.1**: fix: builds on the PC simulator
- **0.4.0**: IN / SOURCES / OUT / ROUTE tabs, channel window
- **0.3.0**: maintenance
- **0.2.1**: PlatformIO library support
- **0.2.0**: up to 16 channels with 8 outputs each
- **0.1.0**: first version: VU meters, routing matrix, mute and solo
