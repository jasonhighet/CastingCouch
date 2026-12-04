// VST 2.x compatibility header (core): the names JUCE's VST2 wrapper expects, laid out to the VST 2.4 binary
// interface. Not Steinberg's file. Values and layouts follow the clean-room reverse-engineered headers in
// https://github.com/Xaymar/vst2sdk (BSD 3-clause, see ../../LICENSE-vst2sdk.txt) and the long-public VST 2.x
// opcode numbering. For personal use: distributing VST2 plug-ins needs a licence from Steinberg.
#pragma once

#include <cstdint>

#if defined(_WIN32)
 #define VSTCALLBACK __cdecl
#else
 #define VSTCALLBACK
#endif

#pragma pack(push, 8)

typedef int16_t VstInt16;
typedef int32_t VstInt32;
typedef int64_t VstInt64;
typedef intptr_t VstIntPtr;

#define kEffectMagic 0x56737450 // 'VstP'

struct AEffect;

typedef VstIntPtr (VSTCALLBACK* audioMasterCallback) (AEffect* effect, VstInt32 opcode, VstInt32 index, VstIntPtr value, void* ptr, float opt);
typedef VstIntPtr (VSTCALLBACK* AEffectDispatcherProc) (AEffect* effect, VstInt32 opcode, VstInt32 index, VstIntPtr value, void* ptr, float opt);
typedef void (VSTCALLBACK* AEffectProcessProc) (AEffect* effect, float** inputs, float** outputs, VstInt32 sampleFrames);
typedef void (VSTCALLBACK* AEffectProcessDoubleProc) (AEffect* effect, double** inputs, double** outputs, VstInt32 sampleFrames);
typedef void (VSTCALLBACK* AEffectSetParameterProc) (AEffect* effect, VstInt32 index, float parameter);
typedef float (VSTCALLBACK* AEffectGetParameterProc) (AEffect* effect, VstInt32 index);

// The plug-in's side of the interface: 22 fields then 56 reserved bytes (vst_effect_t in vst2sdk)
struct AEffect
{
    VstInt32 magic;
    AEffectDispatcherProc dispatcher;
    AEffectProcessProc process;              // accumulating process, deprecated in 2.4
    AEffectSetParameterProc setParameter;
    AEffectGetParameterProc getParameter;
    VstInt32 numPrograms;
    VstInt32 numParams;
    VstInt32 numInputs;
    VstInt32 numOutputs;
    VstInt32 flags;
    VstIntPtr resvd1;
    VstIntPtr resvd2;
    VstInt32 initialDelay;
    VstInt32 realQualities;
    VstInt32 offQualities;
    float ioRatio;
    void* object;
    void* user;
    VstInt32 uniqueID;
    VstInt32 version;
    AEffectProcessProc processReplacing;
    AEffectProcessDoubleProc processDoubleReplacing;
    char future[56];
};

enum VstAEffectFlags
{
    effFlagsHasEditor          = 1 << 0,
    effFlagsCanReplacing       = 1 << 4,
    effFlagsProgramChunks      = 1 << 5,
    effFlagsIsSynth            = 1 << 8,
    effFlagsNoSoundInStop      = 1 << 9,
    effFlagsCanDoubleReplacing = 1 << 12
};

// Host -> plug-in opcodes, VST 1.x
enum AEffectOpcodes
{
    effOpen = 0,
    effClose,               // 1
    effSetProgram,          // 2
    effGetProgram,          // 3
    effSetProgramName,      // 4
    effGetProgramName,      // 5
    effGetParamLabel,       // 6
    effGetParamDisplay,     // 7
    effGetParamName,        // 8
    effGetVu,               // 9, deprecated
    effSetSampleRate,       // 10
    effSetBlockSize,        // 11
    effMainsChanged,        // 12
    effEditGetRect,         // 13
    effEditOpen,            // 14
    effEditClose,           // 15
    effEditDraw,            // 16, deprecated
    effEditMouse,           // 17, deprecated
    effEditKey,             // 18, deprecated
    effEditIdle,            // 19
    effEditTop,             // 20, deprecated
    effEditSleep,           // 21, deprecated
    effIdentify,            // 22, deprecated
    effGetChunk,            // 23
    effSetChunk,            // 24
    effNumOpcodes
};

// Plug-in -> host opcodes, VST 1.x
enum AudioMasterOpcodes
{
    audioMasterAutomate = 0,
    audioMasterVersion,     // 1
    audioMasterCurrentId,   // 2
    audioMasterIdle,        // 3
    audioMasterPinConnected // 4, deprecated
};

#pragma pack(pop)
