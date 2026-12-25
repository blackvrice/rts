#include "platform/sonoryta/SonorytaAudioManager.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <numbers>
#include <utility>
#include <vector>

#include "core/command/AudioCommand.hpp"
#include "core/command/CommandRouterBase.hpp"
#include "platform/AssetPaths.hpp"

namespace rts::platform::sonoryta {

    namespace {
        // Bounds the one-shot voices so a burst of effects never piles up; the oldest
        // still-playing voice is dropped instead.
        constexpr std::size_t kMaxVoices = 64;

        // Released voices return to the engine only after its audio thread lets go of
        // them, so the pool needs headroom beyond kMaxVoices (+ music).
        constexpr ::sonoryta::u32 kEngineVoices = 128;

        ::sonoryta::EngineConfig engineConfig() {
            ::sonoryta::EngineConfig config;
            config.maxVoices = kEngineVoices;
            return config;
        }

        struct ToneSpec {
            float frequency;
            float duration;
            float volumeScale;
        };

        // Per-cue synthesized tone shape.
        ToneSpec toneForCue(const std::string &cue) {
            if (cue == "select") return { 660.0f, 0.055f, 0.45f };
            if (cue == "move") return { 520.0f, 0.07f, 0.42f };
            if (cue == "attack") return { 220.0f, 0.11f, 0.62f };
            if (cue == "fire") return { 880.0f, 0.045f, 0.40f };
            if (cue == "hit") return { 180.0f, 0.08f, 0.50f };
            if (cue == "death") return { 120.0f, 0.18f, 0.58f };
            if (cue == "production") return { 740.0f, 0.13f, 0.48f };
            if (cue == "construction") return { 420.0f, 0.16f, 0.52f };
            if (cue == "shortage") return { 130.0f, 0.12f, 0.70f };
            if (cue == "gather") return { 590.0f, 0.05f, 0.34f };
            if (cue == "victory") return { 920.0f, 0.22f, 0.62f };
            if (cue == "defeat") return { 90.0f, 0.25f, 0.70f };
            if (cue == "alarm") return { 990.0f, 0.35f, 0.80f };
            if (cue == "explosion") return { 75.0f, 0.16f, 0.70f };
            return { 440.0f, 0.06f, 0.40f };
        }
    }

    SonorytaAudioManager::SonorytaAudioManager(core::command::AudioCommandBus &bus,
                                               core::command::AudioCommandRouter &router)
        : IAudioManager(bus, router),
          m_audioRoot(platform::AudioRoot),
          m_engine(engineConfig()) {
        registerHandlers();
    }

    void SonorytaAudioManager::registerHandlers() {
        m_router.on<core::command::PlaySoundCommand>(
            [this](const core::command::PlaySoundCommand &cmd) {
                playSound(cmd.name(), cmd.volume());
            });
        m_router.on<core::command::PlayMusicCommand>(
            [this](const core::command::PlayMusicCommand &cmd) {
                playMusic(cmd.name(), cmd.loop(), cmd.volume());
            });
        m_router.on<core::command::StopMusicCommand>(
            [this](const core::command::StopMusicCommand &) {
                stopMusic();
            });
        m_router.on<core::command::SetMasterVolumeCommand>(
            [this](const core::command::SetMasterVolumeCommand &cmd) {
                setMasterVolume(cmd.volume());
            });
        m_router.on<core::command::PlayCueCommand>(
            [this](const core::command::PlayCueCommand &cmd) {
                playCue(cmd.cue(), cmd.volume());
            });
    }

    void SonorytaAudioManager::ensureStarted() {
        if (m_startAttempted) return;
        m_startAttempted = true;

        // Without an output device the engine falls back to its Null backend, so a
        // failure here only means silence — never a reason to stop the game.
        if (auto started = m_engine.start(); !started) {
            std::cerr << "[Audio] engine start failed: " << started.error().describe() << "\n";
            return;
        }
        std::cout << "[Audio] Sonoryta backend: " << m_engine.backendName() << "\n";
        if (const auto warning = m_engine.lastWarning(); !warning.empty()) {
            std::cerr << "[Audio] " << warning << "\n";
        }
    }

    void SonorytaAudioManager::update() {
        ensureStarted();
        std::erase_if(m_voices, [](const ::sonoryta::Source &voice) {
            return !voice.playing();
        });
        m_engine.update();
    }

    void SonorytaAudioManager::tick(float /*dt*/) {
        // No time-based audio work yet (reserved for fades / ducking).
    }

    float SonorytaAudioManager::scaledGain(const ::sonoryta::ClipHandle clip,
                                           const float volume) const {
        const float gain = std::clamp(volume, 0.0f, 100.0f) / 100.0f * (m_masterVolume / 100.0f);
        // Sonoryta pans mono clips with an equal-power law (-3 dB per side at center).
        // Undo that so centered cues keep the loudness they were authored with.
        const auto info = m_engine.clipInfo(clip);
        return info && info->channels == 1 ? gain * std::numbers::sqrt2_v<float> : gain;
    }

    std::optional<::sonoryta::ClipHandle> SonorytaAudioManager::clip(const std::string &relName) {
        if (const auto it = m_clips.find(relName); it != m_clips.end()) {
            return it->second;
        }

        std::optional<::sonoryta::ClipHandle> handle;
        if (auto loaded = m_engine.loadClip(m_audioRoot / relName)) {
            handle = *loaded;
        } else {
            // Logged once: the miss is cached below. Sonoryta 0.1 decodes WAV only.
            std::cerr << "[Audio] cannot load '" << relName << "': "
                      << loaded.error().describe() << "\n";
        }
        m_clips.emplace(relName, handle);
        return handle;
    }

    std::optional<::sonoryta::ClipHandle> SonorytaAudioManager::cueClip(const std::string &cue) {
        if (const auto it = m_cueClips.find(cue); it != m_cueClips.end()) {
            return it->second;
        }

        constexpr ::sonoryta::u32 kSampleRate = 44100;
        const ToneSpec spec = toneForCue(cue);
        const auto sampleCount = static_cast<std::size_t>(kSampleRate * spec.duration);
        std::vector<float> samples(sampleCount);
        for (std::size_t i = 0; i < sampleCount; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
            const float envelope = 1.0f - static_cast<float>(i) / static_cast<float>(sampleCount);
            const float wave = std::sin(2.0f * std::numbers::pi_v<float> * spec.frequency * t);
            // 30000/32768: the peak level of the original 16-bit tones.
            samples[i] = wave * envelope * spec.volumeScale * (30000.0f / 32768.0f);
        }

        std::optional<::sonoryta::ClipHandle> handle;
        if (auto created = m_engine.createClip(samples, kSampleRate, 1, cue)) {
            handle = *created;
        }
        m_cueClips.emplace(cue, handle);
        return handle;
    }

    void SonorytaAudioManager::playVoice(const ::sonoryta::ClipHandle clip, const float volume) {
        if (m_voices.size() >= kMaxVoices) {
            m_voices.pop_front();
        }

        ::sonoryta::Source voice = m_engine.createSource(clip);
        if (!voice.valid()) return;
        voice.setVolume(scaledGain(clip, volume));
        voice.play();
        m_voices.push_back(std::move(voice));
    }

    void SonorytaAudioManager::playCue(const std::string &cue, const float volume) {
        ensureStarted();
        if (const auto handle = cueClip(cue)) {
            playVoice(*handle, volume);
        }
    }

    void SonorytaAudioManager::playSound(const std::string &relName, const float volume) {
        ensureStarted();
        if (const auto handle = clip(relName)) {
            playVoice(*handle, volume);
        }
    }

    void SonorytaAudioManager::playMusic(const std::string &relName, const bool loop, const float volume) {
        ensureStarted();
        // Release first: starting a track always replaces the current one, even when
        // the new file turns out to be missing.
        m_music.release();
        const auto handle = clip(relName);
        if (!handle) return;

        m_music = m_engine.createSource(*handle);
        m_musicVolume = std::clamp(volume, 0.0f, 100.0f);
        m_music.setLoop(loop);
        m_music.setVolume(scaledGain(*handle, m_musicVolume));
        m_music.play();
    }

    void SonorytaAudioManager::stopMusic() {
        m_music.stop();
    }

    void SonorytaAudioManager::setMasterVolume(const float volume) {
        m_masterVolume = std::clamp(volume, 0.0f, 100.0f);
        // Re-scale the live music; active one-shots keep their launch volume.
        if (m_music.valid()) {
            m_music.setVolume(scaledGain(m_music.clip(), m_musicVolume));
        }
    }

} // namespace rts::platform::sonoryta
