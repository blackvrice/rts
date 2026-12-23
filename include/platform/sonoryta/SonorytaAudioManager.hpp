#pragma once

#include <deque>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>

#include <sonoryta/engine/AudioEngine.hpp>

#include "core/manager/IAudioManager.hpp"

namespace rts::platform::sonoryta {

    // Audio manager backed by the Sonoryta SDK and driven by the AudioThread. It
    // registers handlers on the AudioCommandRouter in its constructor, so playback
    // runs on the audio thread when the thread dispatches drained commands.
    //
    // Sonoryta's engine must be controlled from a single thread. The device is
    // therefore opened lazily on the first call from the AudioThread, not in the
    // constructor (which runs on the main thread).
    class SonorytaAudioManager final : public core::manager::IAudioManager {
    public:
        SonorytaAudioManager(core::command::AudioCommandBus &bus,
                             core::command::AudioCommandRouter &router);

        // Services the engine (device recovery, deferred frees) and drops finished
        // one-shot voices so the active list stays bounded.
        void update() override;
        // Reserved for time-based work (fades); a no-op for now.
        void tick(float dt) override;

    private:
        void registerHandlers();
        void ensureStarted();

        // Returns a cached clip for `relName`, loading it on first use. Returns
        // nullopt (and caches the miss) when the file is absent/unreadable.
        std::optional<::sonoryta::ClipHandle> clip(const std::string &relName);

        void playSound(const std::string &relName, float volume);
        void playMusic(const std::string &relName, bool loop, float volume);
        void stopMusic();
        void setMasterVolume(float volume);

        // Plays a synthesized one-shot tone for a semantic cue key ("select", ...).
        // Clips are generated once per cue and cached.
        void playCue(const std::string &cue, float volume);
        std::optional<::sonoryta::ClipHandle> cueClip(const std::string &cue);

        void playVoice(::sonoryta::ClipHandle clip, float volume);
        // Scales a per-command 0..100 volume by the master gain into a linear gain.
        float scaledGain(::sonoryta::ClipHandle clip, float volume) const;

        std::filesystem::path m_audioRoot;
        // Declared before the sources so it outlives them.
        ::sonoryta::AudioEngine m_engine;
        bool m_startAttempted { false };
        // A null entry records a load miss so a missing file is not retried every play.
        std::unordered_map<std::string, std::optional<::sonoryta::ClipHandle>> m_clips;
        std::unordered_map<std::string, std::optional<::sonoryta::ClipHandle>> m_cueClips;
        std::deque<::sonoryta::Source> m_voices;
        ::sonoryta::Source m_music;
        float m_musicVolume { 100.0f };   // per-command base, before master scale
        float m_masterVolume { 100.0f };
    };

} // namespace rts::platform::sonoryta
