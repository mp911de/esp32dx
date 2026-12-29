set(MT32_SOURCES Analog.cpp BReverbModel.cpp Display.cpp File.cpp LA32FloatWaveGenerator.cpp LA32Ramp.cpp
        LA32WaveGenerator.cpp MidiStreamParser.cpp Part.cpp Partial.cpp PartialManager.cpp Poly.cpp ROMInfo.cpp Synth.cpp
        Tables.cpp TVA.cpp TVF.cpp TVP.cpp VectorKernels.cpp VectorReverbAndMixer.cpp
        sha1/sha1.cpp)
set(MT32_CONFIG "#define MT32EMU_VERSION \"2.8.6\"
#define MT32EMU_VERSION_MAJOR 2
#define MT32EMU_VERSION_MINOR 8
#define MT32EMU_VERSION_PATCH 6
#define MT32EMU_EXPORTS_TYPE 0
#define MT32EMU_WITH_VERSION_TAGGING 0
#define MT32EMU_FASTER_MATH 0
")
