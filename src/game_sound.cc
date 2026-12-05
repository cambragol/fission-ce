#include "game_sound.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <vector>

#include "animation.h"
#include "art.h"
#include "audio.h"
#include "audio_file.h"
#include "combat.h"
#include "critter.h"
#include "debug.h"
#include "game.h"
#include "game_config.h"
#include "input.h"
#include "item.h"
#include "map.h"
#include "memory.h"
#include "mod_config.h"
#include "movie.h"
#include "object.h"
#include "pointer_registry.h"
#include "proto.h"
#include "queue.h"
#include "random.h"
#include "settings.h"
#include "sound_effects_cache.h"
#include "stat.h"
#include "svga.h"
#include "text_object.h"
#include "wav_io.h"
#include "window_manager.h"
#include "worldmap.h"
#include "xfile.h"

namespace fallout {

typedef enum SoundEffectActionType {
    SOUND_EFFECT_ACTION_TYPE_ACTIVE,
    SOUND_EFFECT_ACTION_TYPE_PASSIVE,
} SoundEffectActionType;

static char _aSoundSfx[] = "sound\\sfx\\";
static char _aSoundMusic_0[] = "sound\\music\\";
static char _aSoundSpeech_0[] = "sound\\speech\\";
static char _aSoundPipboy_0[] = "sound\\pipboy\\";
static bool gGameSoundInitialized = false;
static bool gGameSoundDebugEnabled = false;
static bool gMusicEnabled = false;
static int _gsound_background_df_vol = 0;
static int _gsound_background_fade = 0;
static bool gSpeechEnabled = false;
static bool gSoundEffectsEnabled = false;

// number of active effects (max 4)
static int _gsound_active_effect_counter;

// background music
static Sound* gBackgroundSound = nullptr;

static Sound* gSpeechSound = nullptr;
static Sound* gPipboySound = nullptr;

static SoundEndCallback* gBackgroundSoundEndCallback = nullptr;
static SoundEndCallback* gSpeechEndCallback = nullptr;

// Float Speech pool
typedef struct FloatSpeechSlot {
    Sound* sound;
    Object* speaker;
    unsigned int allocSeq;
} FloatSpeechSlot;

static std::vector<FloatSpeechSlot> gFloatSpeechSlots;
static unsigned int gFloatSpeechAllocSeq = 0;

// 0x518E60
static char _snd_lookup_weapon_type[WEAPON_SOUND_EFFECT_COUNT] = {
    'R', // Ready
    'A', // Attack
    'O', // Out of ammo
    'F', // Firing
    'H', // Hit
};

// 0x518E65
static char _snd_lookup_scenery_action[SCENERY_SOUND_EFFECT_COUNT] = {
    'O', // Open
    'C', // Close
    'L', // Lock
    'N', // Unlock
    'U', // Use
};

// 0x518E6C
static GameSoundStorageType _background_storage_requested = GSOUND_STORAGE_INVALID;

// 0x518E70
static GameSoundLoopingMode _background_loop_requested = GSOUND_LOOPING_INVALID;

static char* _sound_sfx_path = _aSoundSfx;
static char* _sound_music_path1 = nullptr;
static char* _sound_music_path2 = nullptr;
static char* _sound_speech_path = _aSoundSpeech_0;
static char* _sound_pipboy_path = _aSoundPipboy_0;

static int gMasterVolume = VOLUME_MAX;
int gMusicVolume = VOLUME_MAX;
static int gSpeechVolume = VOLUME_MAX;
static int gSoundEffectsVolume = VOLUME_MAX;
static int gPipboyVolume = VOLUME_MAX;
static int _detectDevices = -1;
static int _lastTime_1 = 0;
static char _sfx_file_name[13];

// NOTE: I'm mot sure about it's size. Why not MAX_PATH?
//
// 0x596FC2
static char gBackgroundSoundFileName[270];

static void soundEffectsEnable();
static void soundEffectsDisable();
static int soundEffectsIsEnabled();
static void backgroundSoundDisable();
static void backgroundSoundEnable();
static int backgroundSoundGetDuration();
static void speechDisable();
static void speechEnable();
static int _gsound_speech_volume_get_set(int volume);
static void speechPause();
static void speechResume();
static void _gsound_bkg_proc();
static int gameSoundFileOpen(const char* fname, int* sampleRate);
static long _gsound_write_();
static long gameSoundFileTellNotImplemented(int handle);
static int gameSoundFileWrite(int handle, const void* buf, unsigned int size);
static int gameSoundFileClose(int handle);
static int gameSoundFileRead(int handle, void* buf, unsigned int size);
static long gameSoundFileSeek(int handle, long offset, int origin);
static long gameSoundFileTell(int handle);
static long gameSoundFileGetSize(int handle);
static bool gameSoundIsCompressed(char* filePath);
static void speechCallback(void* userData, int event);
static void pipboyCallback(void* userData, int event);
static void floatSpeechCallback(void* userData, int event);
static int _gsound_calc_float_volume(Object* speaker);
static void backgroundSoundCallback(void* userData, int event);
static void soundEffectCallback(void* userData, int event);
static int _gsound_background_allocate(Sound** outSound, GameSoundStorageType storageType, GameSoundLoopingMode loopingMode);
static int gameSoundFindBackgroundSoundPath(char* dest, const char* src);
static int gameSoundFindPipboySoundPath(char* dest, const char* src);
static int gameSoundFindWavEffectPath(char* dest, const char* src);
static int backgroundSoundPlay();
static int speechPlay();
static int pipboySpeechPlay();
static int _gsound_get_music_path(char** out_value, const char* key);
static Sound* _gsound_get_sound_ready_for_effect();
static bool _gsound_file_exists_f(const char* fname);
static int _gsound_setup_paths();

bool isWavFile(const char* path)
{
    const char* ext = strrchr(path, '.');
    if (!ext) return false;
    return (compat_stricmp(ext, ".WAV") == 0 || compat_stricmp(ext, ".wav") == 0);
}

// 0x44FC70
int gameSoundInit()
{
    if (gGameSoundInitialized) {
        if (gGameSoundDebugEnabled) {
            debugPrint("Trying to initialize gsound twice.\n");
        }
        return -1;
    }

    if (!settings.sound.initialize) {
        return 0;
    }

    gGameSoundDebugEnabled = settings.sound.debug;

    if (gGameSoundDebugEnabled) {
        debugPrint("Initializing sound system...");
    }

    int floatAudioChannels = settings.mod_settings.float_audio_channels;
    if (floatAudioChannels < 1) {
        floatAudioChannels = 1;
    }
    gFloatSpeechSlots.assign(floatAudioChannels, FloatSpeechSlot { nullptr, nullptr, 0 });

    if (_gsound_get_music_path(&_sound_music_path1, GAME_CONFIG_MUSIC_PATH1_KEY) != 0) {
        return -1;
    }

    if (_gsound_get_music_path(&_sound_music_path2, GAME_CONFIG_MUSIC_PATH2_KEY) != 0) {
        return -1;
    }

    if (strlen(_sound_music_path1) > 247 || strlen(_sound_music_path2) > 247) {
        if (gGameSoundDebugEnabled) {
            debugPrint("Music paths way too long.\n");
        }
        return -1;
    }

    // gsound_setup_paths
    if (_gsound_setup_paths() != 0) {
        return -1;
    }

    soundSetMemoryProcs(internal_malloc, internal_realloc, internal_free);

    // initialize direct sound
    if (soundInit(_detectDevices, 24, 0x8000, 0x8000, 22050) != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed!\n");
        }

        return -1;
    }

    if (gGameSoundDebugEnabled) {
        debugPrint("success.\n");
    }

    audioFileInit(gameSoundIsCompressed);
    audioInit(gameSoundIsCompressed);

    int cacheSize = settings.sound.cache_size;
    if (cacheSize >= 0x40000) {
        debugPrint("\n!!! Config file needs adustment.  Please remove the ");
        debugPrint("cache_size line and run fallout again.  This will reset ");
        debugPrint("cache_size to the new default, which is expressed in K.\n");
        return -1;
    }

    if (soundEffectsCacheInit(cacheSize << 10, _sound_sfx_path) != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("Unable to initialize sound effects cache.\n");
        }
    }

    if (soundSetDefaultFileIO(gameSoundFileOpen, gameSoundFileClose, gameSoundFileRead, gameSoundFileWrite, gameSoundFileSeek, gameSoundFileTell, gameSoundFileGetSize) != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("Failure setting sound I/O calls.\n");
        }
        return -1;
    }

    tickersAdd(_gsound_bkg_proc);
    gGameSoundInitialized = true;

    // SOUNDS
    if (gGameSoundDebugEnabled) {
        debugPrint("Sounds are ");
    }

    if (settings.sound.sounds) {
        // NOTE: Uninline.
        soundEffectsEnable();
    } else {
        if (gGameSoundDebugEnabled) {
            debugPrint(" not ");
        }
    }

    if (gGameSoundDebugEnabled) {
        debugPrint("on.\n");
    }

    // MUSIC
    if (gGameSoundDebugEnabled) {
        debugPrint("Music is ");
    }

    if (settings.sound.music) {
        // NOTE: Uninline.
        backgroundSoundEnable();
    } else {
        if (gGameSoundDebugEnabled) {
            debugPrint(" not ");
        }
    }

    if (gGameSoundDebugEnabled) {
        debugPrint("on.\n");
    }

    // SPEEECH
    if (gGameSoundDebugEnabled) {
        debugPrint("Speech is ");
    }

    if (settings.sound.speech) {
        // NOTE: Uninline.
        speechEnable();
    } else {
        if (gGameSoundDebugEnabled) {
            debugPrint(" not ");
        }
    }

    if (gGameSoundDebugEnabled) {
        debugPrint("on.\n");
    }

    gMasterVolume = settings.sound.master_volume;
    gameSoundSetMasterVolume(gMasterVolume);

    gMusicVolume = settings.sound.music_volume;
    backgroundSoundSetVolume(gMusicVolume);

    gSoundEffectsVolume = settings.sound.sndfx_volume;
    soundEffectsSetVolume(gSoundEffectsVolume);

    gSpeechVolume = settings.sound.speech_volume;
    speechSetVolume(gSpeechVolume);

    gPipboyVolume = settings.sound.pipboy_volume;
    pipboySpeechSetVolume(gPipboyVolume);

    _gsound_background_fade = 0;
    gBackgroundSoundFileName[0] = '\0';

    return 0;
}

void gameSoundReset()
{
    if (!gGameSoundInitialized) {
        return;
    }

    if (gGameSoundDebugEnabled) {
        debugPrint("Resetting sound system...");
    }

    // NOTE: Uninline.
    speechDelete();
    pipboySpeechDelete();

    if (_gsound_background_df_vol) {
        // NOTE: Uninline.
        backgroundSoundEnable();
    }

    backgroundSoundDelete();

    _gsound_background_fade = 0;

    soundDeleteAll();

    soundEffectsCacheFlush();

    _gsound_active_effect_counter = 0;

    if (gGameSoundDebugEnabled) {
        debugPrint("done.\n");
    }

    return;
}

int gameSoundExit()
{
    if (!gGameSoundInitialized) {
        return -1;
    }

    tickersRemove(_gsound_bkg_proc);

    // NOTE: Uninline.
    speechDelete();
    pipboySpeechDelete();

    backgroundSoundDelete();
    soundExit();
    soundEffectsCacheExit();
    audioFileExit();
    audioExit();

    internal_free(_sound_music_path1);
    internal_free(_sound_music_path2);

    gGameSoundInitialized = false;

    return 0;
}

void soundEffectsEnable()
{
    if (gGameSoundInitialized) {
        gSoundEffectsEnabled = true;
    }
}

void soundEffectsDisable()
{
    if (gGameSoundInitialized) {
        gSoundEffectsEnabled = false;
    }
}

int soundEffectsIsEnabled()
{
    return gSoundEffectsEnabled;
}

// Master volume affects the whole game. A zero value also pauses background music.
int gameSoundSetMasterVolume(int volume)
{
    if (!gGameSoundInitialized) {
        return -1;
    }

    if (volume < VOLUME_MIN && volume > VOLUME_MAX) {
        if (gGameSoundDebugEnabled) {
            debugPrint("Requested master volume out of range.\n");
        }
        return -1;
    }

    if (_gsound_background_df_vol && volume != 0 && backgroundSoundGetVolume() != 0) {
        // NOTE: Uninline.
        backgroundSoundEnable();
        _gsound_background_df_vol = 0;
    }

    if (_soundSetMasterVolume(volume) != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("Error setting master sound volume.\n");
        }
        return -1;
    }

    gMasterVolume = volume;
    if (gMusicEnabled && volume == 0) {
        // NOTE: Uninline.
        backgroundSoundDisable();
        _gsound_background_df_vol = 1;
    }

    return 0;
}

int gameSoundGetMasterVolume()
{
    return gMasterVolume;
}

int soundEffectsSetVolume(int volume)
{
    if (!gGameSoundInitialized || volume < VOLUME_MIN || volume > VOLUME_MAX) {
        if (gGameSoundDebugEnabled) {
            debugPrint("Error setting sfx volume.\n");
        }
        return -1;
    }

    gSoundEffectsVolume = volume;

    return 0;
}

int soundEffectsGetVolume()
{
    return gSoundEffectsVolume;
}

void backgroundSoundDisable()
{
    if (gGameSoundInitialized) {
        if (gMusicEnabled) {
            backgroundSoundDelete();
            movieSetVolume(0);
            gMusicEnabled = false;
        }
    }
}

void backgroundSoundEnable()
{
    if (gGameSoundInitialized) {
        if (!gMusicEnabled) {
            movieSetVolume((int)(gMusicVolume * 0.94));
            gMusicEnabled = true;
            backgroundSoundRestart(GSOUND_LIMIT_AFTER);
        }
    }
}

int backgroundSoundIsEnabled()
{
    return gMusicEnabled;
}

// Music has its own volume, separate from the master setting and movie/pipboy audio.
void backgroundSoundSetVolume(int volume)
{
    if (!gGameSoundInitialized) {
        return;
    }

    if (volume < VOLUME_MIN || volume > VOLUME_MAX) {
        if (gGameSoundDebugEnabled) {
            debugPrint("Requested background volume out of range.\n");
        }
        return;
    }

    gMusicVolume = volume;

    if (_gsound_background_df_vol) {
        backgroundSoundEnable();
        _gsound_background_df_vol = 0;
    }

    if (gMusicEnabled) {
        movieSetVolume((int)(volume * 0.94));
    }

    if (gMusicEnabled) {
        if (gBackgroundSound != nullptr) {
            soundSetVolume(gBackgroundSound, (int)(gMusicVolume * 0.94));
        }
    }

    if (gMusicEnabled) {
        if (volume == 0 || gameSoundGetMasterVolume() == 0) {
            backgroundSoundDisable();
            _gsound_background_df_vol = 1;
        }
    }
}

int backgroundSoundGetVolume()
{
    return gMusicVolume;
}

int _gsound_background_volume_get_set(int volume)
{
    int oldMusicVolume = gMusicVolume;
    backgroundSoundSetVolume(volume);
    return oldMusicVolume;
}

void backgroundSoundSetEndCallback(SoundEndCallback* callback)
{
    gBackgroundSoundEndCallback = callback;
}

int backgroundSoundGetDuration()
{
    return soundGetDuration(gBackgroundSound);
}

/*
    [fileName] is base file name, without path and extension.

    readLimitMode
        GSOUND_LOAD_NO_PLAY = don't auto play sound after loading
        GSOUND_LIMIT_BEFORE = set read limit before soundLoad, autoplay
        GSOUND_LIMIT_AFTER = set read limit after soundLoad, autoplay
    storageType
        GSOUND_MEMORY = load entire sound into memory before playing
        GSOUND_STREAM = stream sound from disk while playing
    loopingMode
        GSOUND_NO_LOOP
        GSOUND_LOOP

    examples:
        backgroundSoundLoad("akiss", GSOUND_LIMIT_AFTER, GSOUND_STREAM, GSOUND_NO_LOOP) (endgame)
        backgroundSoundLoad("10labone", GSOUND_LIMIT_BEFORE, GSOUND_STREAM, GSOUND_LOOP); (endgame)
        backgroundSoundLoad(fileName, readLimitMode, GSOUND_STREAM, GSOUND_LOOP); (map music)
        backgroundSoundLoad("wind2", GSOUND_LIMIT_AFTER, GSOUND_MEMORY, GSOUND_LOOP); (map load sound)

        these use the last storage/loop settings passed to backgroundSoundLoad
        backgroundSoundRestart(GSOUND_LIMIT_BEFORE); (end of of script)
        backgroundSoundRestart(GSOUND_LIMIT_AFTER); (game init, volume change)

    0x45067C
*/

// Loads music by name. The lookup helper supports both loose files and files inside game archives.
int backgroundSoundLoad(const char* fileName, GameSoundReadLimitMode readLimitMode, GameSoundStorageType storageType, GameSoundLoopingMode loopingMode)
{
    int rc;
    char path[COMPAT_MAX_PATH + 1];

    _background_storage_requested = storageType;
    _background_loop_requested = loopingMode;

    if (gBackgroundSoundFileName != fileName) {
        strcpy(gBackgroundSoundFileName, fileName);
    }

    if (!gGameSoundInitialized) {
        return -1;
    }

    if (!gMusicEnabled) {
        return -1;
    }

    if (gGameSoundDebugEnabled) {
        debugPrint("Loading background sound file %s%s...", fileName, ".acm");
    }

    backgroundSoundDelete();

    rc = _gsound_background_allocate(&gBackgroundSound, storageType, loopingMode);
    if (rc != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed because sound could not be allocated.\n");
        }

        gBackgroundSound = nullptr;
        return -1;
    }

    rc = gameSoundFindBackgroundSoundPath(path, fileName);

    if (rc != SOUND_NO_ERROR) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed because the file could not be found.\n");
        }

        soundDelete(gBackgroundSound);
        gBackgroundSound = nullptr;

        return -1;
    }

    // Choose I/O based on file extension
    if (isWavFile(path)) {
        debugPrint("backgroundSoundLoad: Using WAV I/O\n");
        rc = soundSetFileIO(gBackgroundSound,
            wavOpen, wavClose, wavRead, nullptr,
            wavSeek, wavTell, wavGetSize);
    } else {
        debugPrint("backgroundSoundLoad: Using ACM I/O\n");
        rc = soundSetFileIO(gBackgroundSound,
            audioOpen, audioClose, audioRead, nullptr,
            audioSeek, gameSoundFileTellNotImplemented, audioGetSize);
    }

    if (rc != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed because file IO could not be set.\n");
        }

        soundDelete(gBackgroundSound);
        gBackgroundSound = nullptr;

        return -1;
    }

    rc = soundSetChannels(gBackgroundSound, 3);
    if (rc != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed because the channel could not be set.\n");
        }

        soundDelete(gBackgroundSound);
        gBackgroundSound = nullptr;

        return -1;
    }

    if (loopingMode == GSOUND_LOOP) {
        rc = soundSetLooping(gBackgroundSound, 0xFFFF);
        if (rc != SOUND_NO_ERROR) {
            if (gGameSoundDebugEnabled) {
                debugPrint("failed because looping could not be set.\n");
            }

            soundDelete(gBackgroundSound);
            gBackgroundSound = nullptr;

            return -1;
        }
    }

    rc = soundSetCallback(gBackgroundSound, backgroundSoundCallback, nullptr);
    if (rc != SOUND_NO_ERROR) {
        if (gGameSoundDebugEnabled) {
            debugPrint("soundSetCallback failed for background sound\n");
        }
    }

    if (readLimitMode == GSOUND_LIMIT_BEFORE) {
        rc = soundSetReadLimit(gBackgroundSound, 0x40000);
        // This mode limits how much is read before playback starts. Other modes set the limit after loading.
        if (rc != SOUND_NO_ERROR) {
            if (gGameSoundDebugEnabled) {
                debugPrint("unable to set read limit ");
            }
        }
    }

    rc = soundLoad(gBackgroundSound, path);
    if (rc != SOUND_NO_ERROR) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed on call to soundLoad.\n");
        }

        soundDelete(gBackgroundSound);
        gBackgroundSound = nullptr;

        return -1;
    }

    if (readLimitMode != GSOUND_LIMIT_BEFORE) {
        rc = soundSetReadLimit(gBackgroundSound, 0x40000);
        if (rc != 0) {
            if (gGameSoundDebugEnabled) {
                debugPrint("unable to set read limit ");
            }
        }
    }

    if (readLimitMode == GSOUND_LOAD_NO_PLAY) {
        return 0;
    }

    rc = backgroundSoundPlay();
    if (rc != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed starting to play.\n");
        }

        soundDelete(gBackgroundSound);
        gBackgroundSound = nullptr;

        return -1;
    }

    if (gGameSoundDebugEnabled) {
        debugPrint("succeeded.\n");
    }

    return 0;
}

// With "gapless_music" enalbed, avoid reloading a track that is already playing.
int _gsound_background_play_level_music(const char* fileName, GameSoundReadLimitMode readLimitMode)
{
    if (backgoundSoundIsPlaying() && settings.enhancements.gapless_music && !settings.enhancements.strict_vanilla) {
        if (compat_stricmp(fileName, gBackgroundSoundFileName) == 0) {
            return 0;
        }
    }

    return backgroundSoundLoad(fileName, readLimitMode, GSOUND_STREAM, GSOUND_LOOP);
}

void backgroundSoundDelete()
{
    if (gGameSoundInitialized && gMusicEnabled && gBackgroundSound) {
        if (_gsound_background_fade) {
            if (_soundFade(gBackgroundSound, 2000, 0) == 0) {
                gBackgroundSound = nullptr;
                return;
            }
        }

        soundDelete(gBackgroundSound);
        gBackgroundSound = nullptr;
    }
}

void backgroundSoundRestart(GameSoundReadLimitMode readLimitMode)
{
    if (gBackgroundSoundFileName[0] != '\0') {
        if (backgroundSoundLoad(gBackgroundSoundFileName, readLimitMode, _background_storage_requested, _background_loop_requested) != 0) {
            if (gGameSoundDebugEnabled)
                debugPrint(" background restart failed ");
        }
    }
}

//
void backgroundSoundPause()
{
    if (gBackgroundSound != nullptr) {
        soundPause(gBackgroundSound);
    }
}

void backgroundSoundResume()
{
    if (gBackgroundSound != nullptr) {
        soundResume(gBackgroundSound);
    }
}

// TODO: could be made more precise by querying the sound, checking volume, &c.
bool backgoundSoundIsPlaying()
{
    return gBackgroundSound != nullptr;
}

void speechDisable()
{
    if (gGameSoundInitialized) {
        if (gSpeechEnabled) {
            speechDelete();
            gSpeechEnabled = false;
        }
    }
}

void speechEnable()
{
    if (gGameSoundInitialized) {
        if (!gSpeechEnabled) {
            gSpeechEnabled = true;
        }
    }
}

int speechIsEnabled()
{
    return gSpeechEnabled;
}

void speechSetVolume(int volume)
{
    if (!gGameSoundInitialized) {
        return;
    }

    if (volume < VOLUME_MIN || volume > VOLUME_MAX) {
        if (gGameSoundDebugEnabled) {
            debugPrint("Requested speech volume out of range.\n");
        }
        return;
    }

    gSpeechVolume = volume;

    if (gSpeechEnabled) {
        if (gSpeechSound != nullptr) {
            soundSetVolume(gSpeechSound, (int)(volume * 0.69));
        }
    }
}

int speechGetVolume()
{
    return gSpeechVolume;
}

int _gsound_speech_volume_get_set(int volume)
{
    int oldVolume = gSpeechVolume;
    speechSetVolume(volume);
    return oldVolume;
}

void speechSetEndCallback(SoundEndCallback* callback)
{
    gSpeechEndCallback = callback;
}

int speechGetDuration()
{
    return soundGetDuration(gSpeechSound);
}

// Dialogue has its own enable switch and volume, separate from music(background) and Pip-Boy audio.
int speechLoad(const char* fileName, GameSoundReadLimitMode readLimitMode, GameSoundStorageType storageType, GameSoundLoopingMode loopingMode)
{
    char path[COMPAT_MAX_PATH + 1];
    int rc;

    if (!gGameSoundInitialized || !gSpeechEnabled) {
        return -1;
    }

    if (gGameSoundDebugEnabled) {
        debugPrint("Loading speech sound file %s%s...", fileName, ".ACM");
    }

    speechDelete();

    // Allocate sound (default I/O is ACM)
    if (_gsound_background_allocate(&gSpeechSound, storageType, loopingMode)) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed because sound could not be allocated.\n");
        }
        gSpeechSound = nullptr;
        return -1;
    }

    // Find the file (searches .WAV then .ACM)
    if (gameSoundFindSpeechSoundPath(path, fileName) != 0) {
        // WAV files are read directly; ACM files go through the game's audio decoder.
        if (gGameSoundDebugEnabled) {
            debugPrint("failed because the file could not be found.\n");
        }
        soundDelete(gSpeechSound);
        gSpeechSound = nullptr;
        return -1;
    }

    // Determine if it's a WAV file and override I/O if needed
    bool isWav = isWavFile(path);
    if (isWav) {
        if (gGameSoundDebugEnabled) {
            debugPrint("speechLoad: Found WAV file: %s\n", path);
        }
        rc = soundSetFileIO(gSpeechSound, wavOpen, wavClose, wavRead, nullptr,
            wavSeek, wavTell, wavGetSize);
        if (rc != 0) {
            if (gGameSoundDebugEnabled) {
                debugPrint("speechLoad: Failed to set WAV I/O (rc=%d)\n", rc);
            }
            soundDelete(gSpeechSound);
            gSpeechSound = nullptr;
            return -1;
        }
        // Mark as WAV so soundLoad can extract parameters
        gSpeechSound->isWav = true;
    } else {
        // ACM - explicitly set decompressing I/O.
        if (gGameSoundDebugEnabled) {
            debugPrint("speechLoad: Found ACM file: %s\n", path);
        }
        rc = soundSetFileIO(gSpeechSound, audioOpen, audioClose, audioRead, nullptr,
            audioSeek, gameSoundFileTellNotImplemented, audioGetSize);
        if (rc != 0) {
            if (gGameSoundDebugEnabled) {
                debugPrint("speechLoad: Failed to set ACM I/O (rc=%d)\n", rc);
            }
            soundDelete(gSpeechSound);
            gSpeechSound = nullptr;
            return -1;
        }
        gSpeechSound->isWav = false;
    }

    if (loopingMode == GSOUND_LOOP) {
        rc = soundSetLooping(gSpeechSound, 0xFFFF);
        if (rc != SOUND_NO_ERROR) {
            if (gGameSoundDebugEnabled) {
                debugPrint("failed because looping could not be set.\n");
            }
            soundDelete(gSpeechSound);
            gSpeechSound = nullptr;
            return -1;
        }
    }

    rc = soundSetCallback(gSpeechSound, speechCallback, nullptr);
    if (rc != SOUND_NO_ERROR) {
        if (gGameSoundDebugEnabled) {
            debugPrint("soundSetCallback failed for speech sound\n");
        }
    }

    if (readLimitMode == GSOUND_LIMIT_BEFORE) {
        if (soundSetReadLimit(gSpeechSound, 0x40000)) {
            if (gGameSoundDebugEnabled) {
                debugPrint("unable to set read limit ");
            }
        }
    }

    if (soundLoad(gSpeechSound, path)) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed on call to soundLoad.\n");
        }
        soundDelete(gSpeechSound);
        gSpeechSound = nullptr;
        return -1;
    }

    if (readLimitMode != GSOUND_LIMIT_BEFORE) {
        if (soundSetReadLimit(gSpeechSound, 0x40000)) {
            if (gGameSoundDebugEnabled) {
                debugPrint("unable to set read limit ");
            }
        }
    }

    if (readLimitMode == GSOUND_LOAD_NO_PLAY) {
        return 0;
    }

    if (speechPlay()) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed starting to play.\n");
        }
        soundDelete(gSpeechSound);
        gSpeechSound = nullptr;
        return -1;
    }

    if (gGameSoundDebugEnabled) {
        debugPrint("succeeded.\n");
    }

    return 0;
}

int _gsound_speech_play_preloaded()
{
    if (!gGameSoundInitialized) {
        return -1;
    }

    if (!gSpeechEnabled) {
        return -1;
    }

    if (gSpeechSound == nullptr) {
        return -1;
    }

    if (soundIsPlaying(gSpeechSound)) {
        return -1;
    }

    if (soundIsPaused(gSpeechSound)) {
        return -1;
    }

    if (_soundDone(gSpeechSound)) {
        return -1;
    }

    if (speechPlay() != 0) {
        soundDelete(gSpeechSound);
        gSpeechSound = nullptr;

        return -1;
    }

    return 0;
}

void speechDelete()
{
    if (gGameSoundInitialized && gSpeechEnabled) {
        if (gSpeechSound != nullptr) {
            soundDelete(gSpeechSound);
            gSpeechSound = nullptr;
        }
    }
}

static void pipboyCallback(void* userData, int event)
{
    if (event == SOUND_CALLBACK_EVENT_DONE) {
        gPipboySound = nullptr;
    }
}

// Pip-Boy audio is kept separate from speech/dialogue so its volume can be adjusted independntly.
int pipboySpeechLoad(const char* fileName, GameSoundReadLimitMode readLimitMode, GameSoundStorageType storageType, GameSoundLoopingMode loopingMode)
{
    char path[COMPAT_MAX_PATH + 1];
    int rc;
    bool foundWav;

    if (!gGameSoundInitialized) {
        return -1;
    }

    if (!settings.sound.pipboy) {
        return -1;
    }

    if (gGameSoundDebugEnabled) {
        debugPrint("Loading pipboy sound file %s%s...", fileName, ".ACM");
    }

    pipboySpeechDelete();

    if (_gsound_background_allocate(&gPipboySound, storageType, loopingMode)) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed because sound could not be allocated.\n");
        }
        gPipboySound = nullptr;
        return -1;
    }

    if (gameSoundFindPipboySoundPath(path, fileName) != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed because the file could not be found.\n");
        }
        soundDelete(gPipboySound);
        gPipboySound = nullptr;
        return -1;
    }

    foundWav = isWavFile(path);

    if (foundWav) {
        if (gGameSoundDebugEnabled) {
            debugPrint("pipboySpeechLoad: Found WAV file: %s\n", path);
        }
        rc = soundSetFileIO(gPipboySound, wavOpen, wavClose, wavRead, nullptr,
            wavSeek, wavTell, wavGetSize);
        if (rc != 0) {
            if (gGameSoundDebugEnabled) {
                debugPrint("pipboySpeechLoad: Failed to set WAV I/O (rc=%d)\n", rc);
            }
            soundDelete(gPipboySound);
            gPipboySound = nullptr;
            return -1;
        }
        gPipboySound->isWav = true;
    } else {
        if (gGameSoundDebugEnabled) {
            debugPrint("pipboySpeechLoad: Found ACM file: %s\n", path);
        }
        rc = soundSetFileIO(gPipboySound, audioOpen, audioClose, audioRead, nullptr,
            audioSeek, gameSoundFileTellNotImplemented, audioGetSize);
        if (rc != 0) {
            if (gGameSoundDebugEnabled) {
                debugPrint("pipboySpeechLoad: Failed to set ACM I/O (rc=%d)\n", rc);
            }
            soundDelete(gPipboySound);
            gPipboySound = nullptr;
            return -1;
        }
    }

    rc = soundSetCallback(gPipboySound, pipboyCallback, nullptr);
    if (rc != SOUND_NO_ERROR) {
        if (gGameSoundDebugEnabled) {
            debugPrint("soundSetCallback failed for pipboy sound\n");
        }
    }

    if (readLimitMode == GSOUND_LIMIT_BEFORE) {
        rc = soundSetReadLimit(gPipboySound, 0x40000);
        if (rc != SOUND_NO_ERROR) {
            if (gGameSoundDebugEnabled) {
                debugPrint("unable to set read limit ");
            }
        }
    }

    rc = soundLoad(gPipboySound, path);
    if (rc != SOUND_NO_ERROR) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed on call to soundLoad.\n");
        }
        soundDelete(gPipboySound);
        gPipboySound = nullptr;
        return -1;
    }

    if (readLimitMode != GSOUND_LIMIT_BEFORE) {
        rc = soundSetReadLimit(gPipboySound, 0x40000);
        if (rc != 0) {
            if (gGameSoundDebugEnabled) {
                debugPrint("unable to set read limit ");
            }
        }
    }

    if (readLimitMode == GSOUND_LOAD_NO_PLAY) {
        return 0;
    }

    if (pipboySpeechPlay() != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed starting to play.\n");
        }
        soundDelete(gPipboySound);
        gPipboySound = nullptr;
        return -1;
    }

    if (gGameSoundDebugEnabled) {
        debugPrint("succeeded.\n");
    }

    return 0;
}

static int pipboySpeechPlay()
{
    if (gGameSoundDebugEnabled) {
        debugPrint(" playing ");
    }

    soundSetVolume(gPipboySound, (int)(gPipboyVolume * 0.69));

    if (soundPlay(gPipboySound) != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("Unable to play pipboy sound.\n");
        }

        return -1;
    }

    return 0;
}

void pipboySpeechDelete()
{
    if (gGameSoundInitialized) {
        if (gPipboySound != nullptr) {
            soundDelete(gPipboySound);
            gPipboySound = nullptr;
        }
    }
}

void pipboySpeechSetVolume(int volume)
{
    if (!gGameSoundInitialized) {
        return;
    }

    if (volume < VOLUME_MIN || volume > VOLUME_MAX) {
        if (gGameSoundDebugEnabled) {
            debugPrint("Requested pipboy volume out of range.\n");
        }
        return;
    }

    gPipboyVolume = volume;

    if (gPipboySound != nullptr) {
        soundSetVolume(gPipboySound, (int)(volume * 0.69));
    }
}

int pipboySpeechGetVolume()
{
    return gPipboyVolume;
}

void floatSpeechCallback(void* userData, int event)
{
    if (event == SOUND_CALLBACK_EVENT_DONE) {
        int slotIndex = (int)(uintptr_t)userData;
        gFloatSpeechSlots[slotIndex].sound = nullptr;
        gFloatSpeechSlots[slotIndex].speaker = nullptr;
    }
}

static bool _gsound_float_is_obstructed(Object* speaker)
{
    if (speaker->tile == -1 || gDude->tile == -1) {
        return false;
    }

    Object* obstacle = nullptr;
    _make_straight_path(speaker, speaker->tile, gDude->tile, nullptr, &obstacle, 16);
    return obstacle != gDude;
}

// Floating speech gets quieter with distance and can be muffled when something blocks the path to the player.
static double _gsound_calc_float_gain(Object* speaker, int distancePerPerception, int obstructionDampening)
{
    if (speaker == nullptr || gDude == nullptr) {
        return 1.0;
    }

    if (speaker->elevation != gDude->elevation) {
        return 0.0;
    }

    int refDistance = critterGetStat(gDude, STAT_PERCEPTION) * distancePerPerception;
    if (refDistance < 1) {
        refDistance = 1;
    }

    int distance = objectGetDistanceBetween(speaker, gDude);

    double gain = std::clamp(2.0 * (1.0 - (double)distance / (double)refDistance), 0.0, 1.0);
    // The fade starts beyond the distance and goes silence at twice that distance.

    obstructionDampening = std::clamp(obstructionDampening, 0, 100);
    if (obstructionDampening > 0 && _gsound_float_is_obstructed(speaker)) {
        gain *= 1.0 - ((double)obstructionDampening / 100.0);
    }

    return gain;
}

static double _gsound_calc_float_volume_gain()
{
    int volume = std::clamp(settings.mod_settings.float_volume, VOLUME_MIN, VOLUME_MAX);
    return (double)volume / (double)VOLUME_MAX;
}

static int _gsound_calc_float_volume(Object* speaker)
{
    int baseVolume = soundEffectsGetVolume();
    double gain = _gsound_calc_float_gain(speaker, settings.mod_settings.float_distance_per_perception, settings.mod_settings.float_obstruction_dampening) * _gsound_calc_float_volume_gain();
    return (int)(baseVolume * gain);
}

double gameSoundCalcFloatClarity(Object* speaker)
{
    return _gsound_calc_float_gain(speaker, settings.mod_settings.text_scramble_distance_per_perception, settings.mod_settings.text_scramble_obstruction_dampening);
}

static void floatSpeechUpdateVolumes()
{
    for (int i = 0; i < (int)gFloatSpeechSlots.size(); i++) {
        if (gFloatSpeechSlots[i].sound != nullptr) {
            if (critterIsDead(gFloatSpeechSlots[i].speaker)) {
                Object* speaker = gFloatSpeechSlots[i].speaker;
                soundDelete(gFloatSpeechSlots[i].sound);
                textObjectsRemoveByOwner(speaker);
                gFloatSpeechSlots[i].sound = nullptr;
                gFloatSpeechSlots[i].speaker = nullptr;
                continue;
            }

            int volume = _gsound_calc_float_volume(gFloatSpeechSlots[i].speaker);
            soundSetVolume(gFloatSpeechSlots[i].sound, (int)(volume * 0.69));
        }
    }
}

// Floating speech uses a small pool of slots so several characters can speak at once.
bool speechLoadFloat(const char* fileName, Object* speaker)
{
    char path[COMPAT_MAX_PATH + 1];
    int rc;
    bool foundWav;

    if (!gGameSoundInitialized || !gSpeechEnabled) {
        return false;
    }

    if (gGameSoundDebugEnabled) {
        debugPrint("Loading float speech sound file %s%s...", fileName, ".ACM");
    }

    int slotIndex = -1;
    if (speaker != nullptr) {
        // If this speaker is already talking, reuse that slot instead of taking another one.
        for (int i = 0; i < (int)gFloatSpeechSlots.size(); i++) {
            if (gFloatSpeechSlots[i].sound != nullptr && gFloatSpeechSlots[i].speaker == speaker) {
                slotIndex = i;
                break;
            }
        }
    }

    if (slotIndex != -1) {
        soundDelete(gFloatSpeechSlots[slotIndex].sound);
        gFloatSpeechSlots[slotIndex].sound = nullptr;
        gFloatSpeechSlots[slotIndex].speaker = nullptr;
    } else {
        for (int i = 0; i < (int)gFloatSpeechSlots.size(); i++) {
            if (gFloatSpeechSlots[i].sound == nullptr) {
                slotIndex = i;
                break;
            }
        }

        if (slotIndex == -1) {
            // No free slot remains, so the EvictionPolicy in game.cfg decides whether to replace an older sound.
            int evictIndex = -1;

            switch (settings.mod_settings.float_eviction_policy) {
            case FLOAT_SPEECH_EVICTION_POLICY_OLDEST: {
                // Steal the slot with the smallest allocSeq, so a burst of
                // floats never gets silently dropped once the pool is full.
                unsigned int oldestSeq = UINT_MAX;
                for (int i = 0; i < (int)gFloatSpeechSlots.size(); i++) {
                    if (gFloatSpeechSlots[i].allocSeq < oldestSeq) {
                        oldestSeq = gFloatSpeechSlots[i].allocSeq;
                        evictIndex = i;
                    }
                }
                break;
            }
            case FLOAT_SPEECH_EVICTION_POLICY_FURTHEST: {
                // Steal whichever occupied slot's speaker is currently
                // farthest from the player -- but only if the new float's
                // speaker is closer than that, so eviction never makes the
                // pool's overall audibility worse. If the new float is the
                // farthest of all of them (or has no speaker to measure
                // from), it's dropped instead, same as Vanilla below.
                if (speaker != nullptr && gDude != nullptr) {
                    int furthestDistance = objectGetDistanceBetween(speaker, gDude);
                    for (int i = 0; i < (int)gFloatSpeechSlots.size(); i++) {
                        int distance = objectGetDistanceBetween(gFloatSpeechSlots[i].speaker, gDude);
                        if (distance > furthestDistance) {
                            furthestDistance = distance;
                            evictIndex = i;
                        }
                    }
                }
                break;
            }
            default:
                // Vanilla: no eviction, matching how ambient SFX behaves
                // when its own pool is full (soundEffectLoad() above) --
                // leave evictIndex at -1, dropping the new float below.
                break;
            }

            if (evictIndex == -1) {
                if (gGameSoundDebugEnabled) {
                    debugPrint("float speech pool full, dropping new float\n");
                }
                return false;
            }

            if (gGameSoundDebugEnabled) {
                debugPrint("float speech pool full, evicting slot %d\n", evictIndex);
            }
            soundDelete(gFloatSpeechSlots[evictIndex].sound);
            gFloatSpeechSlots[evictIndex].sound = nullptr;
            slotIndex = evictIndex;
        }
    }

    Sound* sound;
    if (_gsound_background_allocate(&sound, GSOUND_MEMORY, GSOUND_NO_LOOP)) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed because sound could not be allocated.\n");
        }
        return false;
    }

    if (gameSoundFindSpeechSoundPath(path, fileName) != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed because the file could not be found.\n");
        }
        soundDelete(sound);
        return false;
    }

    foundWav = isWavFile(path);
    if (foundWav) {
        rc = soundSetFileIO(sound, wavOpen, wavClose, wavRead, nullptr,
            wavSeek, wavTell, wavGetSize);
        if (rc == 0) {
            sound->isWav = true;
        }
    } else {
        rc = soundSetFileIO(sound, audioOpen, audioClose, audioRead, nullptr,
            audioSeek, gameSoundFileTellNotImplemented, audioGetSize);
    }

    if (rc != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed to set float speech I/O (rc=%d)\n", rc);
        }
        soundDelete(sound);
        return false;
    }

    rc = soundSetCallback(sound, floatSpeechCallback, (void*)(uintptr_t)slotIndex);
    if (rc != SOUND_NO_ERROR) {
        if (gGameSoundDebugEnabled) {
            debugPrint("soundSetCallback failed for float speech sound\n");
        }
    }

    rc = soundLoad(sound, path);
    if (rc != SOUND_NO_ERROR) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed on call to soundLoad.\n");
        }
        soundDelete(sound);
        return false;
    }

    soundSetReadLimit(sound, 0x40000);

    int volume = _gsound_calc_float_volume(speaker);
    soundSetVolume(sound, (int)(volume * 0.69));

    if (soundPlay(sound) != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed starting to play.\n");
        }
        soundDelete(sound);
        return false;
    }

    gFloatSpeechSlots[slotIndex].sound = sound;
    gFloatSpeechSlots[slotIndex].speaker = speaker;
    gFloatSpeechSlots[slotIndex].allocSeq = ++gFloatSpeechAllocSeq;

    if (gGameSoundDebugEnabled) {
        debugPrint("succeeded.\n");
    }

    return true;
}

void speechPause()
{
    if (gSpeechSound != nullptr) {
        soundPause(gSpeechSound);
    }
}

void speechResume()
{
    if (gSpeechSound != nullptr) {
        soundResume(gSpeechSound);
    }
}

int _gsound_play_sfx_file_volume(const char* a1, int a2)
{
    Sound* v1;

    if (!gGameSoundInitialized) {
        return -1;
    }

    if (!gSoundEffectsEnabled) {
        return -1;
    }

    v1 = soundEffectLoadWithVolume(a1, nullptr, a2);
    if (v1 == nullptr) {
        return -1;
    }

    soundPlay(v1);

    return 0;
}

// Finds and loads a short effect. Aliases are tried when the exact file is missing.
Sound* soundEffectLoad(const char* name, Object* object)
{
    char path[COMPAT_MAX_PATH + 1];
    Sound* sound;
    int rc;
    bool found = false;

    if (!gGameSoundInitialized || !gSoundEffectsEnabled) {
        return nullptr;
    }

    if (gGameSoundDebugEnabled) {
        debugPrint("Loading sound file %s%s...", name, ".ACM");
    }

    if (_gsound_active_effect_counter >= SOUND_EFFECTS_MAX_COUNT) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed because there are already %d active effects.\n", _gsound_active_effect_counter);
        }
        return nullptr;
    }

    // Allocate sound and set default I/O (cache or ACM)
    sound = _gsound_get_sound_ready_for_effect();
    if (sound == nullptr) {
        if (gGameSoundDebugEnabled) debugPrint("failed.\n");
        return nullptr;
    }

    ++_gsound_active_effect_counter;

    // Try WAV (using the WAV-only finder)
    if (gameSoundFindWavEffectPath(path, name) == 0) {
        found = true;
        if (gGameSoundDebugEnabled) {
            debugPrint("soundEffectLoad: Found WAV file: %s\n", path);
        }
        rc = soundSetFileIO(sound, wavOpen, wavClose, wavRead, nullptr,
            wavSeek, wavTell, wavGetSize);
        if (rc != 0) {
            if (gGameSoundDebugEnabled) {
                debugPrint("soundEffectLoad: Failed to set WAV I/O (rc=%d)\n", rc);
            }
            --_gsound_active_effect_counter;
            soundDelete(sound);
            return nullptr;
        }
        sound->isWav = true;
        goto load;
    }

    // Try primary ACM path
    snprintf(path, sizeof(path), "%s%s%s", _sound_sfx_path, name, ".ACM");
    if (gGameSoundDebugEnabled) {
        debugPrint("soundEffectLoad: Trying ACM path: %s\n", path);
    }
    rc = soundLoad(sound, path);
    if (rc == 0) {
        found = true;
        sound->isWav = false;
        goto load;
    }

    // Alias handling (original logic)
    if (object != nullptr) {
        if (FID_TYPE(object->fid) == OBJ_TYPE_CRITTER && (name[0] == 'H' || name[0] == 'N')) {
            char v9 = name[1];
            if (v9 == 'A' || v9 == 'F' || v9 == 'M') {
                if (v9 == 'A') {
                    if (critterGetStat(object, STAT_GENDER)) {
                        v9 = 'F';
                    } else {
                        v9 = 'M';
                    }
                }
            }

            // Try H%cXXXX%s.ACM
            char aliasPath[COMPAT_MAX_PATH + 1];
            snprintf(aliasPath, sizeof(aliasPath), "%sH%cXXXX%s%s", _sound_sfx_path, v9, name + 6, ".ACM");
            if (gGameSoundDebugEnabled) {
                debugPrint("soundEffectLoad: Trying alias: %s\n", aliasPath + strlen(_sound_sfx_path));
            }
            rc = soundLoad(sound, aliasPath);
            if (rc == 0) {
                strcpy(path, aliasPath);
                found = true;
                sound->isWav = false;
                goto load;
            }

            // If female and failed, try male alias
            if (v9 == 'F') {
                snprintf(aliasPath, sizeof(aliasPath), "%sHMXXXX%s%s", _sound_sfx_path, name + 6, ".ACM");
                if (gGameSoundDebugEnabled) {
                    debugPrint("soundEffectLoad: Trying male alias: %s\n", aliasPath + strlen(_sound_sfx_path));
                }
                rc = soundLoad(sound, aliasPath);
                if (rc == 0) {
                    strcpy(path, aliasPath);
                    found = true;
                    sound->isWav = false;
                    goto load;
                }
            }
        }
    }

    // MAMTNT alias
    if (strncmp(name, "MALIEU", 6) == 0 || strncmp(name, "MAMTN2", 6) == 0) {
        char aliasPath[COMPAT_MAX_PATH + 1];
        snprintf(aliasPath, sizeof(aliasPath), "%sMAMTNT%s%s", _sound_sfx_path, name + 6, ".ACM");
        if (gGameSoundDebugEnabled) {
            debugPrint("soundEffectLoad: Trying MAMTNT alias: %s\n", aliasPath + strlen(_sound_sfx_path));
        }
        rc = soundLoad(sound, aliasPath);
        if (rc == 0) {
            strcpy(path, aliasPath);
            found = true;
            sound->isWav = false;
            goto load;
        }
    }

    // All attempts failed
    if (!found) {
        if (gGameSoundDebugEnabled) {
            debugPrint("soundEffectLoad: All attempts failed.\n");
        }
        --_gsound_active_effect_counter;
        soundDelete(sound);
        return nullptr;
    }

load:
    // ----- Final load (only if we set I/O for WAV; for ACM we already loaded) -----
    // For ACM, we already called soundLoad above, so we should not call it again.
    // But for WAV, we need to load after setting I/O.
    if (found && sound->isWav) {
        rc = soundLoad(sound, path);
        // ACM was loaded during the search above. WAV needs this load after its reader is set up.
        if (rc != 0) {
            if (gGameSoundDebugEnabled) {
                debugPrint("soundEffectLoad: WAV soundLoad failed with rc=%d\n", rc);
            }
            --_gsound_active_effect_counter;
            soundDelete(sound);
            return nullptr;
        }
    }

    if (gGameSoundDebugEnabled) debugPrint("succeeded.\n");
    return sound;
}

Sound* soundEffectLoadWithVolume(const char* name, Object* object, int volume)
{
    Sound* sound = soundEffectLoad(name, object);

    if (sound != nullptr) {
        soundSetVolume(sound, (volume * gSoundEffectsVolume) / VOLUME_MAX);
    }

    return sound;
}

void soundEffectDelete(Sound* sound)
{
    if (!gGameSoundInitialized) {
        return;
    }

    if (!gSoundEffectsEnabled) {
        return;
    }

    if (soundIsPlaying(sound)) {
        if (gGameSoundDebugEnabled) {
            debugPrint("Trying to manually delete a sound effect after it has started playing.\n");
        }
        return;
    }

    if (soundDelete(sound) != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("Unable to delete sound effect -- active effect counter may get out of sync.\n");
        }
        return;
    }

    --_gsound_active_effect_counter;
}

int _gsnd_anim_sound(Sound* sound, void* a2)
{
    if (!gGameSoundInitialized) {
        return 0;
    }

    if (!gSoundEffectsEnabled) {
        return 0;
    }

    if (sound == nullptr) {
        return 0;
    }

    soundPlay(sound);

    return 0;
}

int soundEffectPlay(Sound* sound)
{
    if (!gGameSoundInitialized) {
        return -1;
    }

    if (!gSoundEffectsEnabled) {
        return -1;
    }

    if (sound == nullptr) {
        return -1;
    }

    soundPlay(sound);

    return 0;
}

// Effects outside the visible play area are reduced according to distance and the player's Perception.
int _gsound_compute_relative_volume(Object* obj)
{
    int type;
    int v3;
    Object* v7;
    Rect v12;
    Rect v14;
    Rect iso_win_rect;
    int distance;
    int perception;

    v3 = 0x7FFF;

    if (obj) {
        type = FID_TYPE(obj->fid);
        if (type == 0 || type == 1 || type == 2) {
            v7 = objectGetOwner(obj);
            if (!v7) {
                v7 = obj;
            }

            objectGetRect(v7, &v14);

            windowGetRect(gIsoWindow, &iso_win_rect);

            if (rectIntersection(&v14, &iso_win_rect, &v12) == -1) {
                distance = objectGetDistanceBetween(v7, gDude);
                perception = critterGetStat(gDude, STAT_PERCEPTION);
                if (distance > perception) {
                    if (distance < 2 * perception) {
                        v3 = 0x7FFF - 0x5554 * (distance - perception) / perception;
                    } else {
                        v3 = 0x2AAA;
                    }
                } else {
                    v3 = 0x7FFF;
                }
            }
        }
    }

    return v3;
}

// Builds the sound file name from the character art, animation, and action details.
char* sfxBuildCharName(Object* a1, int anim, int extra)
{
    char v7[13];
    char v8;
    char v9;

    if (artCopyFileName(FID_TYPE(a1->fid), artGetIndex(a1->fid), v7) == -1) {
        return nullptr;
    }

    if (anim == ANIM_TAKE_OUT) {
        if (_art_get_code(anim, extra, &v8, &v9) == -1) {
            return nullptr;
        }
    } else {
        if (_art_get_code(anim, (a1->fid & 0xF000) >> 12, &v8, &v9) == -1) {
            return nullptr;
        }
    }

    // TODO: Check.
    if (anim == ANIM_FALL_FRONT || anim == ANIM_FALL_BACK) {
        if (extra == CHARACTER_SOUND_EFFECT_PASS_OUT) {
            v8 = 'Y';
        } else if (extra == CHARACTER_SOUND_EFFECT_DIE) {
            v8 = 'Z';
        }
    } else if ((anim == ANIM_THROW_PUNCH || anim == ANIM_KICK_LEG) && extra == CHARACTER_SOUND_EFFECT_CONTACT) {
        v8 = 'Z';
    }

    snprintf(_sfx_file_name, sizeof(_sfx_file_name), "%s%c%c", v7, v8, v9);
    compat_strupr(_sfx_file_name);
    return _sfx_file_name;
}

// sfx_build_ambient_name
char* gameSoundBuildAmbientSoundEffectName(const char* a1)
{
    snprintf(_sfx_file_name, sizeof(_sfx_file_name), "A%6s%1d", a1, 1);
    compat_strupr(_sfx_file_name);
    return _sfx_file_name;
}

// sfx_build_interface_name
char* gameSoundBuildInterfaceName(const char* a1)
{
    snprintf(_sfx_file_name, sizeof(_sfx_file_name), "N%6s%1d", a1, 1);
    compat_strupr(_sfx_file_name);
    return _sfx_file_name;
}

// sfx_build_weapon_name
// Weapon sound names encode the action, weapon, attack style, and target material for hits.
char* sfxBuildWeaponName(int effectType, Object* weapon, int hitMode, Object* target)
{
    int soundVariant;
    char weaponSoundCode;
    char effectTypeCode;
    char materialCode;
    Proto* proto;

    weaponSoundCode = weaponGetSoundId(weapon);
    effectTypeCode = _snd_lookup_weapon_type[effectType];

    if (effectType != WEAPON_SOUND_EFFECT_READY
        && effectType != WEAPON_SOUND_EFFECT_OUT_OF_AMMO) {
        if (hitMode != HIT_MODE_LEFT_WEAPON_PRIMARY
            && hitMode != HIT_MODE_RIGHT_WEAPON_PRIMARY
            && hitMode != HIT_MODE_PUNCH) {
            soundVariant = 2;
        } else {
            soundVariant = 1;
        }
    } else {
        soundVariant = 1;
    }

    int damageType = weaponGetDamageType(nullptr, weapon);

    // SFALL
    if (effectTypeCode != 'H' || target == nullptr || damageType == explosionGetDamageType() || damageType == DAMAGE_TYPE_PLASMA || damageType == DAMAGE_TYPE_EMP) {
        materialCode = 'X';
    } else {
        const int type = FID_TYPE(target->fid);
        int material;
        switch (type) {
        case OBJ_TYPE_ITEM:
            protoGetProto(target->pid, &proto);
            material = proto->item.material;
            break;
        case OBJ_TYPE_SCENERY:
            protoGetProto(target->pid, &proto);
            material = proto->scenery.material;
            break;
        case OBJ_TYPE_WALL:
            protoGetProto(target->pid, &proto);
            material = proto->wall.material;
            break;
        default:
            material = -1;
            break;
        }

        switch (material) {
        case MATERIAL_TYPE_GLASS:
        case MATERIAL_TYPE_METAL:
        case MATERIAL_TYPE_PLASTIC:
            materialCode = 'M';
            break;
        case MATERIAL_TYPE_WOOD:
            materialCode = 'W';
            break;
        case MATERIAL_TYPE_DIRT:
        case MATERIAL_TYPE_STONE:
        case MATERIAL_TYPE_CEMENT:
            materialCode = 'S';
            break;
        default:
            materialCode = 'F';
            break;
        }
    }

    snprintf(_sfx_file_name, sizeof(_sfx_file_name), "W%c%c%1d%cXX%1d", effectTypeCode, weaponSoundCode, soundVariant, materialCode, 1);
    compat_strupr(_sfx_file_name);
    return _sfx_file_name;
}

// sfx_build_scenery_name
char* sfxBuildSceneryName(int actionType, int action, const char* name)
{
    char actionTypeCode = actionType == SOUND_EFFECT_ACTION_TYPE_PASSIVE ? 'P' : 'A';
    char actionCode = _snd_lookup_scenery_action[action];

    snprintf(_sfx_file_name, sizeof(_sfx_file_name), "S%c%c%4s%1d", actionTypeCode, actionCode, name, 1);
    compat_strupr(_sfx_file_name);

    return _sfx_file_name;
}

// sfx_build_open_name
char* sfxBuildOpenName(Object* object, int action)
{
    if (FID_TYPE(object->fid) == OBJ_TYPE_SCENERY) {
        char scenerySoundId;
        Proto* proto;
        if (protoGetProto(object->pid, &proto) != -1) {
            scenerySoundId = proto->scenery.soundId;
        } else {
            scenerySoundId = 'A';
        }
        snprintf(_sfx_file_name, sizeof(_sfx_file_name), "S%cDOORS%c", _snd_lookup_scenery_action[action], scenerySoundId);
    } else {
        Proto* proto;
        protoGetProto(object->pid, &proto);
        snprintf(_sfx_file_name, sizeof(_sfx_file_name), "I%cCNTNR%c", _snd_lookup_scenery_action[action], proto->item.soundId);
    }
    compat_strupr(_sfx_file_name);
    return _sfx_file_name;
}

void _gsound_red_butt_press(int btn, int keyCode)
{
    soundPlayFile("ib1p1xx1");
}

void _gsound_red_butt_release(int btn, int keyCode)
{
    soundPlayFile("ib1lu1x1");
}

void _gsound_toggle_butt_press_(int btn, int keyCode)
{
    soundPlayFile("toggle");
}

void _gsound_med_butt_press(int btn, int keyCode)
{
    soundPlayFile("ib2p1xx1");
}

void _gsound_med_butt_release(int btn, int keyCode)
{
    soundPlayFile("ib2lu1x1");
}

void _gsound_lrg_butt_press(int btn, int keyCode)
{
    soundPlayFile("ib3p1xx1");
}

void _gsound_lrg_butt_release(int btn, int keyCode)
{
    soundPlayFile("ib3lu1x1");
}

// Main function for playing a named sound effect immediately.
int soundPlayFile(const char* name)
{
    if (!gGameSoundInitialized) {
        return -1;
    }

    if (!gSoundEffectsEnabled) {
        return -1;
    }

    Sound* sound = soundEffectLoad(name, nullptr);
    if (sound == nullptr) {
        return -1;
    }

    soundPlay(sound);

    return 0;
}

// Called regularly by the game ticker to keep audio running and update floating speech volume.
void _gsound_bkg_proc()
{
    soundContinueAll();

    // Keep floats' volume tracking the player's live distance from
    // their speaker instead of freezing it at trigger time.
    floatSpeechUpdateVolumes();
}

int gameSoundFileOpen(const char* fname, int* sampleRate)
{
    File* stream = fileOpen(fname, "rb");
    if (stream == nullptr) {
        return -1;
    }

    return ptrToInt(stream);
}

// NOTE: Collapsed.
long _gsound_write_()
{
    return -1;
}

// NOTE: Uncollapsed 0x451A1C.
//
// The purpose of this function is unknown. It simply returns -1 without
// actually telling position. This function is used for all game sounds -
// background music, speech, and sound effects. There is another function
// [gameSoundFileTell] which actually provides position.
long gameSoundFileTellNotImplemented(int fileHandle)
{
    return _gsound_write_();
}

// NOTE: Uncollapsed 0x451A1C.
int gameSoundFileWrite(int fileHandle, const void* buf, unsigned int size)
{
    return _gsound_write_();
}

int gameSoundFileClose(int fileHandle)
{
    if (fileHandle == -1) {
        return -1;
    }

    return fileClose((File*)intToPtr(fileHandle, true));
}

int gameSoundFileRead(int fileHandle, void* buffer, unsigned int size)
{
    if (fileHandle == -1) {
        return -1;
    }

    return fileRead(buffer, 1, size, (File*)intToPtr(fileHandle));
}

long gameSoundFileSeek(int fileHandle, long offset, int origin)
{
    if (fileHandle == -1) {
        return -1;
    }

    if (fileSeek((File*)intToPtr(fileHandle), offset, origin) != 0) {
        return -1;
    }

    return fileTell((File*)intToPtr(fileHandle));
}

long gameSoundFileTell(int handle)
{
    if (handle == -1) {
        return -1;
    }

    return fileTell((File*)intToPtr(handle));
}

long gameSoundFileGetSize(int handle)
{
    if (handle == -1) {
        return -1;
    }

    return fileGetSize((File*)intToPtr(handle));
}

bool gameSoundIsCompressed(char* filePath)
{
    return true;
}

void speechCallback(void* userData, int event)
{
    if (event == SOUND_CALLBACK_EVENT_DONE) {
        gSpeechSound = nullptr;

        if (gSpeechEndCallback) {
            gSpeechEndCallback();
        }
    }
}

void backgroundSoundCallback(void* userData, int event)
{
    if (event == SOUND_CALLBACK_EVENT_DONE) {
        gBackgroundSound = nullptr;

        if (gBackgroundSoundEndCallback) {
            gBackgroundSoundEndCallback();
        }
    }
}

void soundEffectCallback(void* userData, int event)
{
    if (event == SOUND_CALLBACK_EVENT_DONE) {
        --_gsound_active_effect_counter;
    }
}

// storageType relates to sound type
// loopingMode relates to sound flags
// Creates a sound object with the requested memory or streaming and looping behaviour.
int _gsound_background_allocate(Sound** soundPtr, GameSoundStorageType storageType, GameSoundLoopingMode loopingMode)
{
    int soundFlags = SOUND_FLAG_0x02 | SOUND_16BIT;
    int type = 0;
    if (storageType == GSOUND_MEMORY) {
        type |= SOUND_TYPE_MEMORY;
    } else if (storageType == GSOUND_STREAM) {
        type |= SOUND_TYPE_STREAMING;
    }

    if (loopingMode == GSOUND_NO_LOOP) {
        type |= SOUND_TYPE_FIRE_AND_FORGET;
    } else if (loopingMode == GSOUND_LOOP) {
        soundFlags |= SOUND_LOOPING;
    }

    Sound* sound = soundAllocate(type, soundFlags);
    if (sound == nullptr) {
        return -1;
    }

    *soundPtr = sound;

    return 0;
}

// Music lookup checks loose WAV files, loose ACM files, then those formats inside the game archives.
int gameSoundFindBackgroundSoundPath(char* dest, const char* src)
{
    char path[COMPAT_MAX_PATH + 1];
    char upperSrc[COMPAT_MAX_PATH + 1];
    int fileSize;

    strcpy(upperSrc, src);
    compat_strupr(upperSrc);

    // Try loose files - .WAV first
    snprintf(path, sizeof(path), "%s%s%s", _sound_music_path1, src, ".WAV");
    if (_gsound_file_exists_f(path)) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }
    snprintf(path, sizeof(path), "%s%s%s", _sound_music_path2, src, ".WAV");
    if (_gsound_file_exists_f(path)) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    // Then .ACM loose files
    snprintf(path, sizeof(path), "%s%s%s", _sound_music_path1, src, ".ACM");
    if (_gsound_file_exists_f(path)) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }
    snprintf(path, sizeof(path), "%s%s%s", _sound_music_path2, src, ".ACM");
    if (_gsound_file_exists_f(path)) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    // VFS (DAT archives) - .WAV first
    snprintf(path, sizeof(path), "sound/music/%s.WAV", upperSrc);
    // Archive paths use forward slashes, even when lose-file paths use backslashes.
    if (dbGetFileSize(path, &fileSize) == 0) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    // VFS .ACM fallback
    snprintf(path, sizeof(path), "sound/music/%s.ACM", upperSrc);
    if (dbGetFileSize(path, &fileSize) == 0) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    if (gGameSoundDebugEnabled) debugPrint("-- find failed ");
    return -1;
}

// FISSION-VOCK ADD: one-level subfolder search for gameSoundFindSpeechSoundPath().
// Tries .WAV before .ACM in each folder, matching the flat lookup's order.
//
// Loose folders on disk have to be listed first and checked one by one,
// because the OS file search does not expand a wildcard in the middle of a
// path. .dat files store full paths, so a wildcard in the middle of the path
// matches there directly. datPatternMatch() lowercases and slash-normalizes
// only the entry path, not the pattern, so that pattern must already be
// lowercase with '/' separators. fpattern is built without DELIM, so the
// '*' there can also match nested folders.
static bool gameSoundFindSpeechSoundPathInSubfolders(char* dest, const char* src)
{
    static const char* const kExtensions[] = { ".WAV", ".ACM" };

    char path[COMPAT_MAX_PATH + 1];
    char upperSrc[COMPAT_MAX_PATH + 1];
    char pattern[COMPAT_MAX_PATH];
    int fileSize;

    strcpy(upperSrc, src);
    compat_strupr(upperSrc);

    snprintf(pattern, sizeof(pattern), "%s*", _sound_speech_path);

    XList xlist = {};
    if (xlistInitDirectories(pattern, &xlist)) {
        for (int index = 0; index < xlist.fileNamesLength; index++) {
            for (const char* extension : kExtensions) {
                const char* names[] = { src, upperSrc };
                for (const char* name : names) {
                    snprintf(path, sizeof(path), "%s/%s%s", xlist.fileNames[index], name, extension);
                    if (dbGetFileSize(path, &fileSize) == 0) {
                        strncpy(dest, path, COMPAT_MAX_PATH);
                        dest[COMPAT_MAX_PATH] = '\0';
                        xlistFree(&xlist);
                        return true;
                    }
                }
            }
        }
        xlistFree(&xlist);
    }

    for (const char* extension : kExtensions) {
        snprintf(pattern, sizeof(pattern), "sound/speech/*/%s%s", src, extension);
        compat_strlwr(pattern);

        xlist = {};
        if (xlistInit(pattern, &xlist)) {
            if (xlist.fileNamesLength > 0) {
                strncpy(dest, xlist.fileNames[0], COMPAT_MAX_PATH);
                dest[COMPAT_MAX_PATH] = '\0';
                xlistFree(&xlist);
                return true;
            }
            xlistFree(&xlist);
        }
    }

    return false;
}

// 0x451F94
int gameSoundFindSpeechSoundPath(char* dest, const char* src)
{
    char path[COMPAT_MAX_PATH + 1];
    char upperSrc[COMPAT_MAX_PATH + 1];
    int fileSize;

    strcpy(upperSrc, src);
    compat_strupr(upperSrc);

    // VFS - .WAV (uppercase)
    snprintf(path, sizeof(path), "sound/speech/%s.WAV", upperSrc);
    if (dbGetFileSize(path, &fileSize) == 0) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    // VFS - .WAV (lowercase)
    snprintf(path, sizeof(path), "sound/speech/%s.WAV", src);
    if (dbGetFileSize(path, &fileSize) == 0) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    // Loose: .WAV using config path
    snprintf(path, sizeof(path), "%s%s%s", _sound_speech_path, src, ".WAV");
    if (_gsound_file_exists_f(path)) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    // VFS - .ACM (uppercase)
    snprintf(path, sizeof(path), "sound/speech/%s.ACM", upperSrc);
    if (dbGetFileSize(path, &fileSize) == 0) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    // VFS - .ACM (lowercase)
    snprintf(path, sizeof(path), "sound/speech/%s.ACM", src);
    if (dbGetFileSize(path, &fileSize) == 0) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    // Loose - .ACM using config path (original fallback)
    snprintf(path, sizeof(path), "%s%s%s", _sound_speech_path, src, ".ACM");
    if (_gsound_file_exists_f(path)) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    // FISSION-VOCK ADD: port of fallout2-ce's per-NPC subfolder lookup.
    // Mods often put each NPC's speech in its own subfolder, like the base
    // game does for dialogue heads. Floats have no head to name that folder
    // after, and the folder can't be guessed from the filename either (an
    // NPC named "AHS-7" has lines like "ahs71.acm" in an "ahs7\" folder, so
    // trimming trailing digits would cut off part of the name). Search one
    // folder level down for a match instead of guessing.
    if (gameSoundFindSpeechSoundPathInSubfolders(dest, src)) {
        return 0;
    }

    if (gGameSoundDebugEnabled) debugPrint("-- speech find failed ");
    return -1;
}

// Pip-Boy audio follows the same search order as speech, but uses its own folder.
static int gameSoundFindPipboySoundPath(char* dest, const char* src)
{
    char path[COMPAT_MAX_PATH + 1];
    char upperSrc[COMPAT_MAX_PATH + 1];
    int fileSize;

    strcpy(upperSrc, src);
    compat_strupr(upperSrc);

    // VFS - .WAV (uppercase)
    snprintf(path, sizeof(path), "sound/pipboy/%s.WAV", upperSrc);
    if (dbGetFileSize(path, &fileSize) == 0) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    // VFS - .WAV (lowercase)
    snprintf(path, sizeof(path), "sound/pipboy/%s.WAV", src);
    if (dbGetFileSize(path, &fileSize) == 0) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    // Loose: .WAV using config path
    snprintf(path, sizeof(path), "%s%s%s", _sound_pipboy_path, src, ".WAV");
    if (_gsound_file_exists_f(path)) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    // VFS - .ACM (uppercase)
    snprintf(path, sizeof(path), "sound/pipboy/%s.ACM", upperSrc);
    if (dbGetFileSize(path, &fileSize) == 0) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    // VFS - .ACM (lowercase)
    snprintf(path, sizeof(path), "sound/pipboy/%s.ACM", src);
    if (dbGetFileSize(path, &fileSize) == 0) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    // Loose - .ACM using config path (original fallback)
    snprintf(path, sizeof(path), "%s%s%s", _sound_pipboy_path, src, ".ACM");
    if (_gsound_file_exists_f(path)) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    if (gGameSoundDebugEnabled) debugPrint("-- pipboy find failed ");
    return -1;
}

// Sound effects can use loose or archived WAV files; ACM is handled as a fallback by the caller.
int gameSoundFindWavEffectPath(char* dest, const char* src)
{
    char path[COMPAT_MAX_PATH + 1];
    char upperSrc[COMPAT_MAX_PATH + 1];
    int fileSize;

    strcpy(upperSrc, src);
    compat_strupr(upperSrc);

    // VFS - try uppercase first (DAT standard)
    snprintf(path, sizeof(path), "sound/sfx/%s.WAV", upperSrc);
    if (dbGetFileSize(path, &fileSize) == 0) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    // VFS - try lowercase (for mods/loose files in VFS)
    snprintf(path, sizeof(path), "sound/sfx/%s.WAV", src);
    if (dbGetFileSize(path, &fileSize) == 0) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    // Loose files - try the sfx path
    snprintf(path, sizeof(path), "%s%s%s", _sound_sfx_path, src, ".WAV");
    if (_gsound_file_exists_f(path)) {
        strncpy(dest, path, COMPAT_MAX_PATH);
        dest[COMPAT_MAX_PATH] = '\0';
        return 0;
    }

    if (gGameSoundDebugEnabled) debugPrint("-- WAV not found ");
    return -1;
}

int backgroundSoundPlay()
{
    int result;

    if (gGameSoundDebugEnabled) {
        debugPrint(" playing ");
    }

    if (_gsound_background_fade) {
        soundSetVolume(gBackgroundSound, 1);
        result = _soundFade(gBackgroundSound, 2000, (int)(gMusicVolume * 0.94));
    } else {
        soundSetVolume(gBackgroundSound, (int)(gMusicVolume * 0.94));
        result = soundPlay(gBackgroundSound);
    }

    if (result != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("Unable to play background sound.\n");
        }

        result = -1;
    }

    return result;
}

int speechPlay()
{
    if (gGameSoundDebugEnabled) {
        debugPrint(" playing ");
    }

    soundSetVolume(gSpeechSound, (int)(gSpeechVolume * 0.69));

    if (soundPlay(gSpeechSound) != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("Unable to play speech sound.\n");
        }

        return -1;
    }

    return 0;
}

// Reads a music folder from the config and adds a trailing slash if the user left one off.
int _gsound_get_music_path(char** out_value, const char* key)
{
    size_t len;
    char* copy;
    char* value;

    if (!configGetString(&gGameConfig, GAME_CONFIG_SOUND_KEY, key, &value)) {
        *out_value = internal_strdup(_aSoundMusic_0);
        return 0;
    }

    len = strlen(value);

    if (value[len - 1] == '\\' || value[len - 1] == '/') {
        // Keep a path that already ends in either kind of slash as it is.
        *out_value = internal_strdup(value);
        return 0;
    }

    copy = (char*)internal_malloc(len + 2);
    if (copy == nullptr) {
        if (gGameSoundDebugEnabled) {
            debugPrint("Out of memory in gsound_get_music_path.\n");
        }
        return -1;
    }

    strcpy(copy, value);
    copy[len] = '\\';
    copy[len + 1] = '\0';

    if (!configSetString(&gGameConfig, GAME_CONFIG_SOUND_KEY, key, copy)) {
        internal_free(copy);

        if (gGameSoundDebugEnabled) {
            debugPrint("config_set_string failed in gsound_music_path.\n");
        }

        return -1;
    }

    if (!configGetString(&gGameConfig, GAME_CONFIG_SOUND_KEY, key, &value)) {
        internal_free(copy);

        if (gGameSoundDebugEnabled) {
            debugPrint("config_get_string failed in gsound_music_path.\n");
        }

        return -1;
    }

    internal_free(copy);

    *out_value = internal_strdup(value);
    return 0;
}

// Prepares a short effect and connects it to the cache or directly to ACM file reading.
Sound* _gsound_get_sound_ready_for_effect()
{
    int rc;

    Sound* sound = soundAllocate(SOUND_TYPE_MEMORY | SOUND_TYPE_FIRE_AND_FORGET, SOUND_FLAG_0x02 | SOUND_16BIT);
    if (sound == nullptr) {
        if (gGameSoundDebugEnabled) {
            debugPrint(" Can't allocate sound for effect. ");
        }

        if (gGameSoundDebugEnabled) {
            debugPrint("soundAllocate returned: %d, %s\n", 0, soundGetErrorDescription(0));
        }

        return nullptr;
    }

    if (soundEffectsCacheInitialized()) {
        rc = soundSetFileIO(sound, soundEffectsCacheFileOpen, soundEffectsCacheFileClose, soundEffectsCacheFileRead, soundEffectsCacheFileWrite, soundEffectsCacheFileSeek, soundEffectsCacheFileTell, soundEffectsCacheFileLength);
    } else {
        rc = soundSetFileIO(sound, audioOpen, audioClose, audioRead, nullptr, audioSeek, gameSoundFileTellNotImplemented, audioGetSize);
    }

    if (rc != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("Can't set file IO on sound effect.\n");
        }

        if (gGameSoundDebugEnabled) {
            debugPrint("soundSetFileIO returned: %d, %s\n", rc, soundGetErrorDescription(rc));
        }

        soundDelete(sound);

        return nullptr;
    }

    rc = soundSetCallback(sound, soundEffectCallback, nullptr);
    if (rc != 0) {
        if (gGameSoundDebugEnabled) {
            debugPrint("failed because the callback could not be set.\n");
        }

        if (gGameSoundDebugEnabled) {
            debugPrint("soundSetCallback returned: %d, %s\n", rc, soundGetErrorDescription(rc));
        }

        soundDelete(sound);

        return nullptr;
    }

    soundSetVolume(sound, gSoundEffectsVolume);

    return sound;
}

// Check file for existence.
bool _gsound_file_exists_f(const char* fname)
{
    FILE* f = compat_fopen(fname, "rb");
    if (f == nullptr) {
        return false;
    }

    fclose(f);

    return true;
}

// gsound_setup_paths
int _gsound_setup_paths()
{
    // TODO: Incomplete.

    return 0;
}

int _gsound_sfx_q_start()
{
    return ambientSoundEffectEventProcess(nullptr, nullptr);
}

// Schedules the next ambient map sound and plays the selected one, except during combat.
int ambientSoundEffectEventProcess(Object* a1, void* data)
{
    queueClearByEventType(EVENT_TYPE_GSOUND_SFX_EVENT, nullptr);

    AmbientSoundEffectEvent* soundEffectEvent = (AmbientSoundEffectEvent*)data;
    int ambientSoundEffectIndex = -1;
    if (soundEffectEvent != nullptr) {
        ambientSoundEffectIndex = soundEffectEvent->ambientSoundEffectIndex;
    } else {
        if (wmSfxMaxCount() > 0) {
            ambientSoundEffectIndex = wmSfxRollNextIdx();
        }
    }

    AmbientSoundEffectEvent* nextSoundEffectEvent = (AmbientSoundEffectEvent*)internal_malloc(sizeof(*nextSoundEffectEvent));
    if (nextSoundEffectEvent == nullptr) {
        return -1;
    }

    // No current map name means there is no place-specific ambient sound to schedule.
    if (gMapHeader.name[0] == '\0') {
        return 0;
    }

    int delay = 10 * randomBetween(15, 20);
    if (wmSfxMaxCount() > 0) {
        nextSoundEffectEvent->ambientSoundEffectIndex = wmSfxRollNextIdx();
        if (queueAddEvent(delay, nullptr, nextSoundEffectEvent, EVENT_TYPE_GSOUND_SFX_EVENT) == -1) {
            return -1;
        }
    }

    if (isInCombat()) {
        ambientSoundEffectIndex = -1;
    }

    if (ambientSoundEffectIndex != -1) {
        char* fileName;
        if (wmSfxIdxName(ambientSoundEffectIndex, &fileName) == 0) {
            int v7 = _get_bk_time();
            if (getTicksBetween(v7, _lastTime_1) >= 5000) {
                if (soundPlayFile(fileName) == -1) {
                    debugPrint("\nGsound: playing ambient map sfx: %s.  FAILED", fileName);
                } else {
                    debugPrint("\nGsound: playing ambient map sfx: %s", fileName);
                }
            }
            _lastTime_1 = v7;
        }
    }

    return 0;
}

} // namespace fallout
