// ==============================================================================
// VRAudioPlayer.h - Native Android MediaPlayer & SoundPool for Quest 3 VR
// Authentic Minecraft: Legacy Console Edition Background Music & SFX
// ==============================================================================

#pragma once

#include <android_native_app_glue.h>
#include <string>
#include <unordered_map>

class VRAudioPlayer {
public:
    static VRAudioPlayer& Instance() {
        static VRAudioPlayer s_instance;
        return s_instance;
    }

    void Initialize(android_app* app);
    void PlayMenuMusic(const std::string& track = "music/menu1.ogg");
    void StopMusic();
    void SetMusicVolume(float volume);
    void SetSFXVolume(float volume) { m_sfxVolume = volume; }
    float GetSFXVolume() const { return m_sfxVolume; }
    void PlaySFX(const std::string& sound, float volume = 1.0f, float pitch = 1.0f);

private:
    VRAudioPlayer();
    ~VRAudioPlayer();

    int LoadSound(const std::string& sound);

    android_app* m_app;
    jobject m_mediaPlayer;
    jobject m_soundPool;
    float m_musicVolume;
    float m_sfxVolume;
    bool m_musicPlaying;
    std::unordered_map<std::string, int> m_soundMap;
};
