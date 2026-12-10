#pragma once

#include <stdint.h>
#include <windows.h>
#include <unknwn.h>

// Direct Steinberg ASIO 2.3 COM binary interface (Win32 x86 ABI)
// On x86 Windows:
// - IUnknown methods (slots 0..2) use __stdcall
// - IASIO methods (slots 3..23) use __thiscall
// - ASIOCallbacks function pointers use __cdecl

#pragma pack(push, 4)

typedef long ASIOBool;
static constexpr ASIOBool ASIOFalse = 0;
static constexpr ASIOBool ASIOTrue = 1;

typedef double ASIOSampleRate;

typedef long ASIOError;
static constexpr ASIOError ASE_OK = 0;
static constexpr ASIOError ASE_SUCCESS = 0x3f4847a0;
static constexpr ASIOError ASE_NotPresent = -1000;
static constexpr ASIOError ASE_HWMalfunction = -999;
static constexpr ASIOError ASE_InvalidParameter = -998;
static constexpr ASIOError ASE_InvalidMode = -997;
static constexpr ASIOError ASE_SPNotAdvancing = -996;
static constexpr ASIOError ASE_NoClock = -995;
static constexpr ASIOError ASE_NoMemory = -994;

typedef long ASIOSampleType;
static constexpr ASIOSampleType ASIOSTInt16MSB = 0;
static constexpr ASIOSampleType ASIOSTInt24MSB = 1;
static constexpr ASIOSampleType ASIOSTInt32MSB = 2;
static constexpr ASIOSampleType ASIOSTFloat32MSB = 3;
static constexpr ASIOSampleType ASIOSTFloat64MSB = 4;
static constexpr ASIOSampleType ASIOSTInt32MSB16 = 8;
static constexpr ASIOSampleType ASIOSTInt32MSB18 = 9;
static constexpr ASIOSampleType ASIOSTInt32MSB20 = 10;
static constexpr ASIOSampleType ASIOSTInt32MSB24 = 11;
static constexpr ASIOSampleType ASIOSTInt16LSB = 16;
static constexpr ASIOSampleType ASIOSTInt24LSB = 17;
static constexpr ASIOSampleType ASIOSTInt32LSB = 18;
static constexpr ASIOSampleType ASIOSTFloat32LSB = 19;
static constexpr ASIOSampleType ASIOSTFloat64LSB = 20;
static constexpr ASIOSampleType ASIOSTInt32LSB16 = 24;
static constexpr ASIOSampleType ASIOSTInt32LSB18 = 25;
static constexpr ASIOSampleType ASIOSTInt32LSB20 = 26;
static constexpr ASIOSampleType ASIOSTInt32LSB24 = 27;

struct ASIOSamples {
    unsigned long hi;
    unsigned long lo;
};

struct ASIOTimeStamp {
    unsigned long hi;
    unsigned long lo;
};

struct ASIOClockSource {
    long index;
    long associatedChannel;
    long associatedGroup;
    ASIOBool isCurrentSource;
    char name[32];
};

struct ASIOChannelInfo {
    long channel;
    ASIOBool isInput;
    ASIOBool isActive;
    long channelGroup;
    ASIOSampleType type;
    char name[32];
};

struct ASIOBufferInfo {
    ASIOBool isInput;
    long channelNum;
    void* buffers[2];
};

struct ASIOTimeCode {
    double speed;
    ASIOSamples timeCodeSamples;
    unsigned long flags;
    char future[64];
};

struct AsioTimeInfo {
    double speed;
    ASIOTimeStamp systemTime;
    ASIOSamples samplePosition;
    ASIOSampleRate sampleRate;
    unsigned long flags;
    char reserved[12];
};

struct ASIOTime {
    long reserved[4];
    AsioTimeInfo timeInfo;
    ASIOTimeCode timeCode;
};

// asioMessage selectors
static constexpr long kAsioSelectorSupported = 1;
static constexpr long kAsioEngineVersion = 2;
static constexpr long kAsioResetRequest = 3;
static constexpr long kAsioBufferSizeChange = 4;
static constexpr long kAsioResyncRequest = 5;
static constexpr long kAsioLatenciesChanged = 6;
static constexpr long kAsioSupportsTimeInfo = 7;
static constexpr long kAsioSupportsTimeCode = 8;
static constexpr long kAsioMMCCommand = 9;
static constexpr long kAsioSupportsInputMonitor = 10;
static constexpr long kAsioSupportsInputGain = 11;
static constexpr long kAsioSupportsInputMeter = 12;
static constexpr long kAsioSupportsOutputGain = 13;
static constexpr long kAsioSupportsOutputMeter = 14;
static constexpr long kAsioOverload = 15;

struct ASIOCallbacks {
    void(__cdecl* bufferSwitch)(long doubleBufferIndex, ASIOBool directProcess);
    void(__cdecl* sampleRateDidChange)(ASIOSampleRate sRate);
    long(__cdecl* asioMessage)(long selector, long value, void* message, double* opt);
    ASIOTime*(__cdecl* bufferSwitchTimeInfo)(ASIOTime* params, long doubleBufferIndex, ASIOBool directProcess);
};

#pragma pack(pop)

// Explicit x86 __thiscall vtable invocation wrapper for IASIO
// Guarantees exact ABI compatibility across MSVC, Clang, and MinGW-w64 on x86!
#if defined(_MSC_VER)
#define ASIO_THISCALL __thiscall
#else
#define ASIO_THISCALL __attribute__((thiscall))
#endif

struct IASIOVtbl {
    // IUnknown (slots 0..2, __stdcall)
    HRESULT(WINAPI* QueryInterface)(void* self, REFIID riid, void** ppvObject);
    ULONG(WINAPI* AddRef)(void* self);
    ULONG(WINAPI* Release)(void* self);

    // IASIO (slots 3..23, __thiscall)
    ASIOBool(ASIO_THISCALL* init)(void* self, void* sysHandle);
    void(ASIO_THISCALL* getDriverName)(void* self, char* name);
    long(ASIO_THISCALL* getDriverVersion)(void* self);
    void(ASIO_THISCALL* getErrorMessage)(void* self, char* string);
    ASIOError(ASIO_THISCALL* start)(void* self);
    ASIOError(ASIO_THISCALL* stop)(void* self);
    ASIOError(ASIO_THISCALL* getChannels)(void* self, long* numInputChannels, long* numOutputChannels);
    ASIOError(ASIO_THISCALL* getLatencies)(void* self, long* inputLatency, long* outputLatency);
    ASIOError(ASIO_THISCALL* getBufferSize)(void* self, long* minSize, long* maxSize, long* preferredSize, long* granularity);
    ASIOError(ASIO_THISCALL* canSampleRate)(void* self, ASIOSampleRate sampleRate);
    ASIOError(ASIO_THISCALL* getSampleRate)(void* self, ASIOSampleRate* sampleRate);
    ASIOError(ASIO_THISCALL* setSampleRate)(void* self, ASIOSampleRate sampleRate);
    ASIOError(ASIO_THISCALL* getClockSources)(void* self, ASIOClockSource* clocks, long* numSources);
    ASIOError(ASIO_THISCALL* setClockSource)(void* self, long reference);
    ASIOError(ASIO_THISCALL* getSamplePosition)(void* self, ASIOSamples* sPos, ASIOTimeStamp* tStamp);
    ASIOError(ASIO_THISCALL* getChannelInfo)(void* self, ASIOChannelInfo* info);
    ASIOError(ASIO_THISCALL* createBuffers)(void* self, ASIOBufferInfo* bufferInfos, long numChannels, long bufferSize, ASIOCallbacks* callbacks);
    ASIOError(ASIO_THISCALL* disposeBuffers)(void* self);
    ASIOError(ASIO_THISCALL* controlPanel)(void* self);
    ASIOError(ASIO_THISCALL* future)(void* self, long selector, void* opt);
    ASIOError(ASIO_THISCALL* outputReady)(void* self);
};

struct IASIOObj {
    IASIOVtbl* lpVtbl;
};
