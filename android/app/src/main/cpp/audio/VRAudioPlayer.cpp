// ==============================================================================
// VRAudioPlayer.cpp - Native Android MediaPlayer & SoundPool for Quest 3 VR
// Plays Authentic C418 Soundtrack (Moog City / Menu 1..4) and Console UI & In-game SFX
// ==============================================================================

#include "VRAudioPlayer.h"
#include <android/log.h>
#include <jni.h>
#include <vector>

#define LOG_TAG "MCLegacy"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

VRAudioPlayer::VRAudioPlayer()
    : m_app(nullptr), m_mediaPlayer(nullptr), m_soundPool(nullptr),
      m_musicVolume(0.7f), m_sfxVolume(1.0f), m_musicPlaying(false) {
}

VRAudioPlayer::~VRAudioPlayer() {
    StopMusic();
    if (m_soundPool && m_app && m_app->activity && m_app->activity->vm) {
        JavaVM* vm = m_app->activity->vm;
        JNIEnv* env = nullptr;
        if (vm->AttachCurrentThread(&env, nullptr) == JNI_OK && env) {
            jclass spClass = env->GetObjectClass(m_soundPool);
            jmethodID relMethod = env->GetMethodID(spClass, "release", "()V");
            if (relMethod) {
                env->CallVoidMethod(m_soundPool, relMethod);
            }
            env->DeleteGlobalRef(m_soundPool);
        }
        m_soundPool = nullptr;
    }
}

void VRAudioPlayer::Initialize(android_app* app) {
    m_app = app;
    if (!m_app || !m_app->activity || !m_app->activity->vm) {
        LOGE("VRAudioPlayer::Initialize failed - invalid android_app");
        return;
    }

    JavaVM* vm = m_app->activity->vm;
    JNIEnv* env = nullptr;
    if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) {
        LOGE("VRAudioPlayer::Initialize failed to attach JNI");
        return;
    }

    // Try SoundPool.Builder first (API 21+)
    jclass spBuilderClass = env->FindClass("android/media/SoundPool$Builder");
    if (spBuilderClass && !env->ExceptionCheck()) {
        jmethodID bCtor = env->GetMethodID(spBuilderClass, "<init>", "()V");
        jobject builder = env->NewObject(spBuilderClass, bCtor);
        jmethodID setMax = env->GetMethodID(spBuilderClass, "setMaxStreams", "(I)Landroid/media/SoundPool$Builder;");
        env->CallObjectMethod(builder, setMax, (jint)24);
        jmethodID buildMethod = env->GetMethodID(spBuilderClass, "build", "()Landroid/media/SoundPool;");
        jobject spObj = env->CallObjectMethod(builder, buildMethod);
        if (spObj && !env->ExceptionCheck()) {
            m_soundPool = env->NewGlobalRef(spObj);
        }
    }

    if (!m_soundPool) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        // Fallback: new SoundPool(24, AudioManager.STREAM_MUSIC (3), 0)
        jclass spClass = env->FindClass("android/media/SoundPool");
        jmethodID spCtor = env->GetMethodID(spClass, "<init>", "(III)V");
        jobject spObj = env->NewObject(spClass, spCtor, (jint)24, (jint)3, (jint)0);
        if (spObj && !env->ExceptionCheck()) {
            m_soundPool = env->NewGlobalRef(spObj);
        }
    }

    if (m_soundPool) {
        LOGI("VRAudioPlayer: SoundPool created successfully (24 streams)");
    } else {
        LOGE("VRAudioPlayer: Failed to create SoundPool!");
        return;
    }

    // Preload essential sound effects so they are ready in memory immediately
    static const char* preloadList[] = {
        "Sound/random/click.m4a",
        "Sound/random/pop.m4a",
        "Sound/random/hurt.m4a",
        "Sound/random/explode.m4a",
        "Sound/random/fuse.m4a",
        "Sound/random/bow.m4a",
        "Sound/random/door_open.m4a",
        "Sound/random/door_close.m4a",
        "Sound/damage/fallsmall.m4a",
        "Sound/damage/fallbig1.m4a",
        "Sound/damage/fallbig2.m4a",
        "Sound/step/grass1.m4a", "Sound/step/grass2.m4a", "Sound/step/grass3.m4a", "Sound/step/grass4.m4a",
        "Sound/step/stone1.m4a", "Sound/step/stone2.m4a", "Sound/step/stone3.m4a", "Sound/step/stone4.m4a",
        "Sound/step/wood1.m4a", "Sound/step/wood2.m4a", "Sound/step/wood3.m4a", "Sound/step/wood4.m4a",
        "Sound/step/sand1.m4a", "Sound/step/sand2.m4a", "Sound/step/sand3.m4a", "Sound/step/sand4.m4a",
        "Sound/step/gravel2.m4a", "Sound/step/gravel3.m4a", "Sound/step/gravel4.m4a",
        "Sound/mob/zombie1.m4a", "Sound/mob/zombie2.m4a", "Sound/mob/zombie3.m4a",
        "Sound/mob/zombiehurt1.m4a", "Sound/mob/zombiehurt2.m4a", "Sound/mob/zombiedeath.m4a",
        "Sound/mob/creeper1.m4a", "Sound/mob/creeper2.m4a", "Sound/mob/creeper3.m4a", "Sound/mob/creeper4.m4a",
        "Sound/mob/creeperdeath.m4a",
        "Sound/mob/skeleton1.m4a", "Sound/mob/skeleton2.m4a", "Sound/mob/skeleton3.m4a",
        "Sound/mob/skeletonhurt1.m4a", "Sound/mob/skeletonhurt2.m4a", "Sound/mob/skeletonhurt3.m4a", "Sound/mob/skeletonhurt4.m4a",
        "Sound/mob/cow1.m4a", "Sound/mob/cow2.m4a", "Sound/mob/cow3.m4a", "Sound/mob/cow4.m4a",
        "Sound/mob/cowhurt1.m4a", "Sound/mob/cowhurt2.m4a", "Sound/mob/cowhurt3.m4a",
        "Sound/mob/pig1.m4a", "Sound/mob/pig2.m4a", "Sound/mob/pig3.m4a", "Sound/mob/pigdeath.m4a",
        "Sound/mob/sheep1.m4a", "Sound/mob/sheep2.m4a", "Sound/mob/sheep3.m4a",
        "Sound/mob/spider1.m4a", "Sound/mob/spider2.m4a", "Sound/mob/spider3.m4a", "Sound/mob/spider4.m4a",
        "Sound/mob/spiderdeath.m4a",
        "Sound/mob/chicken1.m4a", "Sound/mob/chicken2.m4a", "Sound/mob/chicken3.m4a",
        "Sound/mob/chickenhurt1.m4a", "Sound/mob/chickenhurt2.m4a"
    };

    int preloadedCount = 0;
    for (size_t i = 0; i < sizeof(preloadList) / sizeof(preloadList[0]); ++i) {
        if (LoadSound(preloadList[i]) > 0) {
            preloadedCount++;
        }
    }
    LOGI("VRAudioPlayer initialized: %d sound effects preloaded.", preloadedCount);
}

int VRAudioPlayer::LoadSound(const std::string& sound) {
    if (sound.empty() || !m_soundPool) return -1;

    // Check cache first (covers both loaded sounds and previously failed lookups)
    auto it = m_soundMap.find(sound);
    if (it != m_soundMap.end()) {
        return it->second;
    }

    // Normalize legacy paths
    std::string path = sound;
    if (path == "Sound/click.wav" || path == "sound/click.wav" || path == "Sound/click") path = "sound/random/click.ogg";
    else if (path == "Sound/btn_Back.wav" || path == "sound/btn_Back.wav") path = "sound/random/click.ogg";
    else if (path == "Sound/pop.wav" || path == "sound/pop.wav") path = "sound/random/pop.ogg";

    auto it2 = m_soundMap.find(path);
    if (it2 != m_soundMap.end()) {
        m_soundMap[sound] = it2->second;
        return it2->second;
    }

    if (!m_app || !m_app->activity || !m_app->activity->vm) {
        m_soundMap[sound] = -1;
        return -1;
    }
    JavaVM* vm = m_app->activity->vm;
    JNIEnv* env = nullptr;
    if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) {
        m_soundMap[sound] = -1;
        return -1;
    }

    jobject activityObj = m_app->activity->clazz;
    jclass actClass = env->GetObjectClass(activityObj);
    jmethodID getAssetsMethod = env->GetMethodID(actClass, "getAssets", "()Landroid/content/res/AssetManager;");
    jobject assetMgrObj = env->CallObjectMethod(activityObj, getAssetsMethod);

    jclass assetMgrClass = env->GetObjectClass(assetMgrObj);
    jmethodID openFdMethod = env->GetMethodID(assetMgrClass, "openFd", "(Ljava/lang/String;)Landroid/content/res/AssetFileDescriptor;");

    // Build candidate path list (priority: lowercase sound/ with .ogg, then .m4a, then legacy)
    std::vector<std::string> candidates;
    std::string lowerPath = path;
    if (lowerPath.rfind("Sound/", 0) == 0) {
        lowerPath = "sound/" + lowerPath.substr(6);
    }

    // If path ends with .m4a, try .ogg first since 85%+ of sound assets are .ogg
    if (lowerPath.size() > 4 && lowerPath.substr(lowerPath.size() - 4) == ".m4a") {
        candidates.push_back(lowerPath.substr(0, lowerPath.size() - 4) + ".ogg");
    }
    candidates.push_back(lowerPath);
    if (path != lowerPath) {
        if (path.size() > 4 && path.substr(path.size() - 4) == ".m4a") {
            candidates.push_back(path.substr(0, path.size() - 4) + ".ogg");
        }
        candidates.push_back(path);
    }
    candidates.push_back("Media/" + lowerPath);

    jobject afdObj = nullptr;
    for (const auto& cand : candidates) {
        jstring candStr = env->NewStringUTF(cand.c_str());
        afdObj = env->CallObjectMethod(assetMgrObj, openFdMethod, candStr);
        env->DeleteLocalRef(candStr);

        if (env->ExceptionCheck() || !afdObj) {
            env->ExceptionClear();
            afdObj = nullptr;
        } else {
            break; // Successfully opened asset
        }
    }

    if (!afdObj) {
        // [FIX-AUDIO-LAG] Permanently cache failed lookup to avoid repeated JNI exception storm every tick
        m_soundMap[sound] = -1;
        m_soundMap[path] = -1;
        env->DeleteLocalRef(assetMgrClass);
        env->DeleteLocalRef(assetMgrObj);
        env->DeleteLocalRef(actClass);
        return -1;
    }

    jclass spClass = env->GetObjectClass(m_soundPool);
    jmethodID loadMethod = env->GetMethodID(spClass, "load", "(Landroid/content/res/AssetFileDescriptor;I)I");
    jint soundId = env->CallIntMethod(m_soundPool, loadMethod, afdObj, (jint)1);

    jclass afdClass = env->GetObjectClass(afdObj);
    jmethodID closeAfdMethod = env->GetMethodID(afdClass, "close", "()V");
    env->CallVoidMethod(afdObj, closeAfdMethod);

    env->DeleteLocalRef(afdClass);
    env->DeleteLocalRef(spClass);
    env->DeleteLocalRef(afdObj);
    env->DeleteLocalRef(assetMgrClass);
    env->DeleteLocalRef(assetMgrObj);
    env->DeleteLocalRef(actClass);

    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        m_soundMap[sound] = -1;
        m_soundMap[path] = -1;
        return -1;
    }

    int finalId = (int)soundId;
    m_soundMap[sound] = finalId;
    m_soundMap[path] = finalId;
    return finalId;
}

void VRAudioPlayer::PlaySFX(const std::string& sound, float volume, float pitch) {
    if (!m_soundPool) return;

    float finalVol = volume * m_sfxVolume;
    if (finalVol <= 0.001f) return;
    if (finalVol > 1.0f) finalVol = 1.0f;

    // Pitch clamped between 0.5f and 2.0f for SoundPool
    if (pitch < 0.5f) pitch = 0.5f;
    if (pitch > 2.0f) pitch = 2.0f;

    int soundId = LoadSound(sound);
    if (soundId <= 0) return;

    JavaVM* vm = m_app->activity->vm;
    JNIEnv* env = nullptr;
    if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) return;

    jclass spClass = env->GetObjectClass(m_soundPool);
    if (!spClass || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    jmethodID playMethod = env->GetMethodID(spClass, "play", "(IFFIIF)I");
    if (!playMethod || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(spClass);
        return;
    }
    jint streamId = env->CallIntMethod(m_soundPool, playMethod, (jint)soundId, (jfloat)finalVol, (jfloat)finalVol, (jint)1, (jint)0, (jfloat)pitch);
    env->DeleteLocalRef(spClass);

    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }

    if (streamId > 0) {
        LOGI("[AUDIO SFX] Played: %s (id: %d, stream: %d, vol: %.2f, pitch: %.2f)", sound.c_str(), soundId, streamId, finalVol, pitch);
    }
}

void VRAudioPlayer::PlayMenuMusic(const std::string& track) {
    if (!m_app || !m_app->activity || !m_app->activity->vm) return;
    if (m_musicPlaying) return;

    JavaVM* vm = m_app->activity->vm;
    JNIEnv* env = nullptr;
    if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) {
        LOGE("Failed to attach JNI thread for audio playback");
        return;
    }

    jobject activityObj = m_app->activity->clazz;

    // 1. Get Assets: activity.getAssets()
    jclass actClass = env->GetObjectClass(activityObj);
    jmethodID getAssetsMethod = env->GetMethodID(actClass, "getAssets", "()Landroid/content/res/AssetManager;");
    jobject assetMgrObj = env->CallObjectMethod(activityObj, getAssetsMethod);
    env->DeleteLocalRef(actClass);

    // 2. Open FileDescriptor: assetMgr.openFd(track)
    jclass assetMgrClass = env->GetObjectClass(assetMgrObj);
    jmethodID openFdMethod = env->GetMethodID(assetMgrClass, "openFd", "(Ljava/lang/String;)Landroid/content/res/AssetFileDescriptor;");
    env->DeleteLocalRef(assetMgrClass);
    jstring trackStr = env->NewStringUTF(track.c_str());
    jobject afdObj = env->CallObjectMethod(assetMgrObj, openFdMethod, trackStr);
    env->DeleteLocalRef(trackStr);
    env->DeleteLocalRef(assetMgrObj);

    if (env->ExceptionCheck() || !afdObj) {
        env->ExceptionClear();
        assetMgrObj = env->CallObjectMethod(activityObj, getAssetsMethod);
        assetMgrClass = env->GetObjectClass(assetMgrObj);
        openFdMethod = env->GetMethodID(assetMgrClass, "openFd", "(Ljava/lang/String;)Landroid/content/res/AssetFileDescriptor;");
        env->DeleteLocalRef(assetMgrClass);
        std::string fallback = "Media/" + track;
        jstring fbStr = env->NewStringUTF(fallback.c_str());
        afdObj = env->CallObjectMethod(assetMgrObj, openFdMethod, fbStr);
        env->DeleteLocalRef(fbStr);
        env->DeleteLocalRef(assetMgrObj);
        if (env->ExceptionCheck() || !afdObj) {
            env->ExceptionClear();
            LOGE("Failed to open audio track asset: %s", track.c_str());
            return;
        }
    }

    // 3. Extract fd, startOffset, length from AssetFileDescriptor
    jclass afdClass = env->GetObjectClass(afdObj);
    jmethodID getFdMethod = env->GetMethodID(afdClass, "getFileDescriptor", "()Ljava/io/FileDescriptor;");
    jmethodID getStartMethod = env->GetMethodID(afdClass, "getStartOffset", "()J");
    jmethodID getLenMethod = env->GetMethodID(afdClass, "getLength", "()J");
    jmethodID closeAfdMethod = env->GetMethodID(afdClass, "close", "()V");

    jobject fdObj = env->CallObjectMethod(afdObj, getFdMethod);
    jlong startOffset = env->CallLongMethod(afdObj, getStartMethod);
    jlong length = env->CallLongMethod(afdObj, getLenMethod);
    env->DeleteLocalRef(afdClass);

    // 4. Create and start MediaPlayer
    jclass mpClass = env->FindClass("android/media/MediaPlayer");
    jmethodID mpCtor = env->GetMethodID(mpClass, "<init>", "()V");
    jobject mpObj = env->NewObject(mpClass, mpCtor);

    jmethodID setDataSourceMethod = env->GetMethodID(mpClass, "setDataSource", "(Ljava/io/FileDescriptor;JJ)V");
    env->CallVoidMethod(mpObj, setDataSourceMethod, fdObj, startOffset, length);
    env->DeleteLocalRef(fdObj);

    env->CallVoidMethod(afdObj, closeAfdMethod);
    env->DeleteLocalRef(afdObj);

    jmethodID setLoopingMethod = env->GetMethodID(mpClass, "setLooping", "(Z)V");
    env->CallVoidMethod(mpObj, setLoopingMethod, JNI_TRUE);

    jmethodID setVolumeMethod = env->GetMethodID(mpClass, "setVolume", "(FF)V");
    env->CallVoidMethod(mpObj, setVolumeMethod, m_musicVolume, m_musicVolume);

    jmethodID prepareMethod = env->GetMethodID(mpClass, "prepare", "()V");
    env->CallVoidMethod(mpObj, prepareMethod);

    jmethodID startMethod = env->GetMethodID(mpClass, "start", "()V");
    env->CallVoidMethod(mpObj, startMethod);

    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
        LOGE("Exception occurred while starting MediaPlayer");
        env->DeleteLocalRef(mpObj);
        env->DeleteLocalRef(mpClass);
        return;
    }

    m_mediaPlayer = env->NewGlobalRef(mpObj);
    env->DeleteLocalRef(mpObj);
    env->DeleteLocalRef(mpClass);
    m_musicPlaying = true;
    LOGI("Authentic C418 menu music started successfully (%s)", track.c_str());
}

void VRAudioPlayer::StopMusic() {
    if (!m_musicPlaying || !m_mediaPlayer) return;
    if (!m_app || !m_app->activity || !m_app->activity->vm) return;

    JavaVM* vm = m_app->activity->vm;
    JNIEnv* env = nullptr;
    if (vm->AttachCurrentThread(&env, nullptr) == JNI_OK && env) {
        jclass mpClass = env->GetObjectClass(m_mediaPlayer);
        jmethodID stopMethod = env->GetMethodID(mpClass, "stop", "()V");
        jmethodID releaseMethod = env->GetMethodID(mpClass, "release", "()V");
        env->CallVoidMethod(m_mediaPlayer, stopMethod);
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->CallVoidMethod(m_mediaPlayer, releaseMethod);
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(mpClass);
        env->DeleteGlobalRef(m_mediaPlayer);
    }
    m_mediaPlayer = nullptr;
    m_musicPlaying = false;
    LOGI("Background music stopped.");
}

void VRAudioPlayer::SetMusicVolume(float volume) {
    m_musicVolume = volume;
    if (m_musicPlaying && m_mediaPlayer && m_app && m_app->activity) {
        JavaVM* vm = m_app->activity->vm;
        JNIEnv* env = nullptr;
        if (vm->AttachCurrentThread(&env, nullptr) == JNI_OK && env) {
            jclass mpClass = env->GetObjectClass(m_mediaPlayer);
            jmethodID setVolumeMethod = env->GetMethodID(mpClass, "setVolume", "(FF)V");
            env->CallVoidMethod(m_mediaPlayer, setVolumeMethod, volume, volume);
            env->DeleteLocalRef(mpClass);
        }
    }
}
