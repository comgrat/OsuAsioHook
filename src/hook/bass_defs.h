#pragma once

#include <stdint.h>
#include <windows.h>

#ifndef QWORD
typedef uint64_t QWORD;
#endif

typedef DWORD HMUSIC;
typedef DWORD HSAMPLE;
typedef DWORD HCHANNEL;
typedef DWORD HSTREAM;
typedef DWORD HRECORD;
typedef DWORD HSYNC;
typedef DWORD HDSP;
typedef DWORD HFX;
typedef DWORD HPLUGIN;

// Error codes
static constexpr int BASS_OK = 0;
static constexpr int BASS_ERROR_MEM = 1;
static constexpr int BASS_ERROR_FILEOPEN = 2;
static constexpr int BASS_ERROR_DRIVER = 3;
static constexpr int BASS_ERROR_BUFLOST = 4;
static constexpr int BASS_ERROR_HANDLE = 5;
static constexpr int BASS_ERROR_FORMAT = 6;
static constexpr int BASS_ERROR_POSITION = 7;
static constexpr int BASS_ERROR_INIT = 8;
static constexpr int BASS_ERROR_START = 9;
static constexpr int BASS_ERROR_ALREADY = 14;
static constexpr int BASS_ERROR_NOCHAN = 18;
static constexpr int BASS_ERROR_ILLTYPE = 19;
static constexpr int BASS_ERROR_ILLPARAM = 20;
static constexpr int BASS_ERROR_DEVICE = 23;
static constexpr int BASS_ERROR_NOPLAY = 24;
static constexpr int BASS_ERROR_FREQ = 25;
static constexpr int BASS_ERROR_NOTAVAIL = 37;
static constexpr int BASS_ERROR_DECODE = 38;
static constexpr int BASS_ERROR_UNKNOWN = -1;

// Device flags
static constexpr DWORD BASS_DEVICE_8BITS = 0x1;
static constexpr DWORD BASS_DEVICE_MONO = 0x2;
static constexpr DWORD BASS_DEVICE_3D = 0x4;
static constexpr DWORD BASS_DEVICE_16BITS = 0x8;
static constexpr DWORD BASS_DEVICE_LATENCY = 0x100;
static constexpr DWORD BASS_DEVICE_CPSPEAKERS = 0x400;
static constexpr DWORD BASS_DEVICE_SPEAKERS = 0x800;
static constexpr DWORD BASS_DEVICE_NOSPEAKER = 0x1000;
static constexpr DWORD BASS_DEVICE_FREQ = 0x4000;
static constexpr DWORD BASS_DEVICE_DSOUND = 0x40000;

static constexpr DWORD BASS_DEVICE_ENABLED = 0x1;
static constexpr DWORD BASS_DEVICE_DEFAULT = 0x2;
static constexpr DWORD BASS_DEVICE_INIT = 0x4;
static constexpr DWORD BASS_DEVICE_LOOPBACK = 0x8;

// Sample / Stream flags
static constexpr DWORD BASS_SAMPLE_8BITS = 1;
static constexpr DWORD BASS_SAMPLE_FLOAT = 256;
static constexpr DWORD BASS_SAMPLE_MONO = 2;
static constexpr DWORD BASS_SAMPLE_LOOP = 4;
static constexpr DWORD BASS_SAMPLE_3D = 8;
static constexpr DWORD BASS_SAMPLE_SOFTWARE = 16;
static constexpr DWORD BASS_SAMPLE_OVER_VOL = 0x10000;
static constexpr DWORD BASS_SAMPLE_OVER_POS = 0x20000;
static constexpr DWORD BASS_SAMPLE_OVER_DIST = 0x30000;

static constexpr DWORD BASS_STREAM_PRESCAN = 0x20000;
static constexpr DWORD BASS_STREAM_AUTOFREE = 0x40000;
static constexpr DWORD BASS_STREAM_RESTRATE = 0x80000;
static constexpr DWORD BASS_STREAM_BLOCK = 0x100000;
static constexpr DWORD BASS_STREAM_DECODE = 0x200000;
static constexpr DWORD BASS_STREAM_STATUS = 0x800000;
static constexpr DWORD BASS_UNICODE = 0x80000000u;

static constexpr DWORD BASS_FX_FREESOURCE = 0x10000;

// Channel active states
static constexpr DWORD BASS_ACTIVE_STOPPED = 0;
static constexpr DWORD BASS_ACTIVE_PLAYING = 1;
static constexpr DWORD BASS_ACTIVE_STALLED = 2;
static constexpr DWORD BASS_ACTIVE_PAUSED = 3;
static constexpr DWORD BASS_ACTIVE_PAUSED_DEVICE = 4;

// Channel attributes
static constexpr DWORD BASS_ATTRIB_FREQ = 1;
static constexpr DWORD BASS_ATTRIB_VOL = 2;
static constexpr DWORD BASS_ATTRIB_PAN = 3;
static constexpr DWORD BASS_ATTRIB_EAXMIX = 4;
static constexpr DWORD BASS_ATTRIB_NOBUFFER = 5;
static constexpr DWORD BASS_ATTRIB_VBR = 6;
static constexpr DWORD BASS_ATTRIB_CPU = 7;
static constexpr DWORD BASS_ATTRIB_SRC = 8;
static constexpr DWORD BASS_ATTRIB_NET_RESUME = 9;
static constexpr DWORD BASS_ATTRIB_SCANINFO = 10;
static constexpr DWORD BASS_ATTRIB_NORAMP = 11;
static constexpr DWORD BASS_ATTRIB_BITRATE = 12;
static constexpr DWORD BASS_ATTRIB_BUFFER = 13;

// BASS_FX attributes
static constexpr DWORD BASS_ATTRIB_TEMPO = 0x10000;
static constexpr DWORD BASS_ATTRIB_TEMPO_PITCH = 0x10001;
static constexpr DWORD BASS_ATTRIB_TEMPO_FREQ = 0x10002;
static constexpr DWORD BASS_ATTRIB_TEMPO_OPTION_USE_AA_FILTER = 0x10010;
static constexpr DWORD BASS_ATTRIB_TEMPO_OPTION_AA_FILTER_LENGTH = 0x10011;
static constexpr DWORD BASS_ATTRIB_TEMPO_OPTION_USE_QUICKALGO = 0x10012;
static constexpr DWORD BASS_ATTRIB_TEMPO_OPTION_SEQUENCE_MS = 0x10013;
static constexpr DWORD BASS_ATTRIB_TEMPO_OPTION_SEEKWINDOW_MS = 0x10014;
static constexpr DWORD BASS_ATTRIB_TEMPO_OPTION_OVERLAP_MS = 0x10015;
static constexpr DWORD BASS_ATTRIB_TEMPO_OPTION_PREVENT_CLICK = 0x10016;
static constexpr DWORD BASS_ATTRIB_REVERSE_DIR = 0x11000;

// ChannelGetData flags
static constexpr DWORD BASS_DATA_AVAILABLE = 0;
static constexpr DWORD BASS_DATA_NOREMOVE = 0x10000000;
static constexpr DWORD BASS_DATA_FIXED = 0x20000000;
static constexpr DWORD BASS_DATA_FLOAT = 0x40000000;
static constexpr DWORD BASS_DATA_FFT256 = 0x80000000u;
static constexpr DWORD BASS_DATA_FFT512 = 0x80000001u;
static constexpr DWORD BASS_DATA_FFT1024 = 0x80000002u;
static constexpr DWORD BASS_DATA_FFT2048 = 0x80000003u;
static constexpr DWORD BASS_DATA_FFT4096 = 0x80000004u;
static constexpr DWORD BASS_DATA_FFT8192 = 0x80000005u;
static constexpr DWORD BASS_DATA_FFT16384 = 0x80000006u;
static constexpr DWORD BASS_DATA_FFT32768 = 0x80000007u;
static constexpr DWORD BASS_DATA_FFT_INDIVIDUAL = 0x10;
static constexpr DWORD BASS_DATA_FFT_NOWINDOW = 0x20;
static constexpr DWORD BASS_DATA_FFT_REMOVEDC = 0x40;
static constexpr DWORD BASS_DATA_FFT_COMPLEX = 0x80;
static constexpr DWORD BASS_DATA_FFT_NYQUIST = 0x100;

// Position modes
static constexpr DWORD BASS_POS_BYTE = 0;
static constexpr DWORD BASS_POS_MUSIC_ORDER = 1;
static constexpr DWORD BASS_POS_OGG = 3;
static constexpr DWORD BASS_POS_INEXACT = 0x08000000;
static constexpr DWORD BASS_POS_DECODE = 0x10000000;

// Config options
static constexpr DWORD BASS_CONFIG_BUFFER = 0;
static constexpr DWORD BASS_CONFIG_UPDATEPERIOD = 1;
static constexpr DWORD BASS_CONFIG_GVOL_SAMPLE = 4;
static constexpr DWORD BASS_CONFIG_GVOL_STREAM = 5;
static constexpr DWORD BASS_CONFIG_GVOL_MUSIC = 6;
static constexpr DWORD BASS_CONFIG_FLOATDSP = 9;
static constexpr DWORD BASS_CONFIG_DEV_BUFFER = 27;
static constexpr DWORD BASS_CONFIG_VISTA_TRUEPOS = 30;
static constexpr DWORD BASS_CONFIG_DEV_DEFAULT = 36;
static constexpr DWORD BASS_CONFIG_UNICODE = 42;

// Channel types
static constexpr DWORD BASS_CTYPE_SAMPLE = 1;
static constexpr DWORD BASS_CTYPE_STREAM = 0x10000;

#pragma pack(push, 4)

struct BASS_DEVICEINFO {
    const char* name;
    const char* driver;
    DWORD flags;
};

struct BASS_INFO {
    DWORD flags;
    DWORD hwsize;
    DWORD hwfree;
    DWORD freesam;
    DWORD free3d;
    DWORD minrate;
    DWORD maxrate;
    BOOL eax;
    DWORD minbuf;
    DWORD dsver;
    DWORD latency;
    DWORD initflags;
    DWORD speakers;
    DWORD freq;
};

struct BASS_CHANNELINFO {
    DWORD freq;
    DWORD chans;
    DWORD flags;
    DWORD ctype;
    DWORD origres;
    HPLUGIN plugin;
    HSAMPLE sample;
    const char* filename;
};

struct BASS_SAMPLE {
    DWORD freq;
    float volume;
    float pan;
    DWORD flags;
    DWORD length;
    DWORD max;
    DWORD origres;
    DWORD chans;
    DWORD mingap;
    DWORD mode3d;
    float mindist;
    float maxdist;
    DWORD iangle;
    DWORD oangle;
    float outvol;
    DWORD vam;
    DWORD priority;
};

typedef void(CALLBACK* FILECLOSEPROC)(void* user);
typedef QWORD(CALLBACK* FILELENPROC)(void* user);
typedef DWORD(CALLBACK* FILEREADPROC)(void* buffer, DWORD length, void* user);
typedef BOOL(CALLBACK* FILESEEKPROC)(QWORD offset, void* user);

struct BASS_FILEPROCS {
    FILECLOSEPROC close;
    FILELENPROC length;
    FILEREADPROC read;
    FILESEEKPROC seek;
};

typedef DWORD(CALLBACK* STREAMPROC)(HSTREAM handle, void* buffer, DWORD length, void* user);
typedef void(CALLBACK* DSPPROC)(HDSP handle, DWORD channel, void* buffer, DWORD length, void* user);

#pragma pack(pop)

// Function pointer typedefs (all BASS exports are __stdcall / WINAPI)
typedef BOOL(WINAPI* PFN_BASS_Init)(int device, DWORD freq, DWORD flags, HWND win, const void* dsguid);
typedef BOOL(WINAPI* PFN_BASS_Free)(void);
typedef DWORD(WINAPI* PFN_BASS_GetDevice)(void);
typedef BOOL(WINAPI* PFN_BASS_SetDevice)(DWORD device);
typedef BOOL(WINAPI* PFN_BASS_GetDeviceInfo)(DWORD device, BASS_DEVICEINFO* info);
typedef BOOL(WINAPI* PFN_BASS_GetInfo)(BASS_INFO* info);
typedef BOOL(WINAPI* PFN_BASS_SetConfig)(DWORD option, DWORD value);
typedef DWORD(WINAPI* PFN_BASS_GetConfig)(DWORD option);
typedef int(WINAPI* PFN_BASS_ErrorGetCode)(void);
typedef BOOL(WINAPI* PFN_BASS_Start)(void);
typedef BOOL(WINAPI* PFN_BASS_Stop)(void);
typedef BOOL(WINAPI* PFN_BASS_Pause)(void);
typedef BOOL(WINAPI* PFN_BASS_IsStarted)(void);
typedef float(WINAPI* PFN_BASS_GetVolume)(void);
typedef BOOL(WINAPI* PFN_BASS_SetVolume)(float volume);

typedef HSTREAM(WINAPI* PFN_BASS_StreamCreate)(DWORD freq, DWORD chans, DWORD flags, STREAMPROC proc, void* user);
typedef HSTREAM(WINAPI* PFN_BASS_StreamCreateFile)(BOOL mem, const void* file, QWORD offset, QWORD length, DWORD flags);
typedef HSTREAM(WINAPI* PFN_BASS_StreamCreateFileUser)(DWORD system, DWORD flags, const BASS_FILEPROCS* procs, void* user);
typedef BOOL(WINAPI* PFN_BASS_StreamFree)(HSTREAM handle);

typedef HSAMPLE(WINAPI* PFN_BASS_SampleLoad)(BOOL mem, const void* file, QWORD offset, DWORD length, DWORD max, DWORD flags);
typedef HSAMPLE(WINAPI* PFN_BASS_SampleCreate)(DWORD length, DWORD freq, DWORD chans, DWORD max, DWORD flags);
typedef BOOL(WINAPI* PFN_BASS_SampleSetData)(HSAMPLE handle, const void* buffer);
typedef BOOL(WINAPI* PFN_BASS_SampleGetData)(HSAMPLE handle, void* buffer);
typedef BOOL(WINAPI* PFN_BASS_SampleGetInfo)(HSAMPLE handle, BASS_SAMPLE* info);
typedef BOOL(WINAPI* PFN_BASS_SampleSetInfo)(HSAMPLE handle, const BASS_SAMPLE* info);
typedef BOOL(WINAPI* PFN_BASS_SampleFree)(HSAMPLE handle);
typedef HCHANNEL(WINAPI* PFN_BASS_SampleGetChannel)(HSAMPLE handle, BOOL onlynew);
typedef BOOL(WINAPI* PFN_BASS_SampleStop)(HSAMPLE handle);

typedef BOOL(WINAPI* PFN_BASS_ChannelPlay)(DWORD handle, BOOL restart);
typedef BOOL(WINAPI* PFN_BASS_ChannelPause)(DWORD handle);
typedef BOOL(WINAPI* PFN_BASS_ChannelStop)(DWORD handle);
typedef DWORD(WINAPI* PFN_BASS_ChannelIsActive)(DWORD handle);
typedef QWORD(WINAPI* PFN_BASS_ChannelGetPosition)(DWORD handle, DWORD mode);
typedef BOOL(WINAPI* PFN_BASS_ChannelSetPosition)(DWORD handle, QWORD pos, DWORD mode);
typedef QWORD(WINAPI* PFN_BASS_ChannelGetLength)(DWORD handle, DWORD mode);
typedef double(WINAPI* PFN_BASS_ChannelBytes2Seconds)(DWORD handle, QWORD pos);
typedef QWORD(WINAPI* PFN_BASS_ChannelSeconds2Bytes)(DWORD handle, double pos);
typedef BOOL(WINAPI* PFN_BASS_ChannelSetAttribute)(DWORD handle, DWORD attrib, float value);
typedef BOOL(WINAPI* PFN_BASS_ChannelGetAttribute)(DWORD handle, DWORD attrib, float* value);
typedef BOOL(WINAPI* PFN_BASS_ChannelSlideAttribute)(DWORD handle, DWORD attrib, float value, DWORD time);
typedef BOOL(WINAPI* PFN_BASS_ChannelIsSliding)(DWORD handle, DWORD attrib);
typedef DWORD(WINAPI* PFN_BASS_ChannelGetData)(DWORD handle, void* buffer, DWORD length);
typedef DWORD(WINAPI* PFN_BASS_ChannelGetLevel)(DWORD handle);
typedef BOOL(WINAPI* PFN_BASS_ChannelGetLevelEx)(DWORD handle, float* levels, float length, DWORD flags);
typedef BOOL(WINAPI* PFN_BASS_ChannelGetInfo)(DWORD handle, BASS_CHANNELINFO* info);
typedef DWORD(WINAPI* PFN_BASS_ChannelFlags)(DWORD handle, DWORD flags, DWORD mask);
typedef BOOL(WINAPI* PFN_BASS_ChannelSetDevice)(DWORD handle, DWORD device);
typedef DWORD(WINAPI* PFN_BASS_ChannelGetDevice)(DWORD handle);

typedef HSTREAM(WINAPI* PFN_BASS_FX_TempoCreate)(DWORD chan, DWORD flags);
typedef HSTREAM(WINAPI* PFN_BASS_FX_ReverseCreate)(DWORD chan, float dec_block, DWORD flags);
typedef float(WINAPI* PFN_BASS_FX_TempoGetRateRatio)(HSTREAM chan);
typedef DWORD(WINAPI* PFN_BASS_FX_TempoGetSource)(HSTREAM chan);
