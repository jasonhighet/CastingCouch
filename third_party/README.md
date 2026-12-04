# third_party

## vst2compat

`vst2compat/pluginterfaces/vst2.x/aeffect.h` and `aeffectx.h` let JUCE build a VST2 plug-in without Steinberg's
VST 2.4 SDK, which Steinberg no longer hands out. They are not Steinberg's files: they give the names JUCE's VST2
wrapper uses, laid out to the VST 2.4 binary interface, with values taken from the clean-room reverse-engineered
headers in [Xaymar/vst2sdk](https://github.com/Xaymar/vst2sdk) (BSD 3-clause, see `LICENSE-vst2sdk.txt`) and the
long-public VST 2.x opcode numbering.

They are for personal use. Distributing a VST2 plug-in needs a licence from Steinberg.

JUCE is fetched by CMake at configure time (see `CMakeLists.txt`); it is not kept here.
