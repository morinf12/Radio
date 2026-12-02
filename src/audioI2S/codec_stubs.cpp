// Stubs for the Vorbis / Opus / FLAC decoders removed from this trimmed copy
// of ESP32-audioI2S (saves ~127 KB of flash). *_AllocateBuffers() returns
// false, so Audio.cpp rejects such streams cleanly instead of playing them.
#include "Audio.h"
#include "flac_decoder/flac_decoder.h"
#include "opus_decoder/opus_decoder.h"
#include "vorbis_decoder/vorbis_decoder.h"

static char s_empty[1] = {0};

// ---- Vorbis -----------------------------------------------------------------
bool             VORBISDecoder_AllocateBuffers() { return false; }
void             VORBISDecoder_FreeBuffers() {}
int32_t          VORBISDecode(uint8_t*, int32_t*, int16_t*) { return -1; }
uint8_t          VORBISGetChannels() { return 0; }
uint32_t         VORBISGetSampRate() { return 0; }
uint32_t         VORBISGetAudioDataStart() { return 0; }
uint8_t          VORBISGetBitsPerSample() { return 0; }
uint32_t         VORBISGetBitRate() { return 0; }
uint16_t         VORBISGetOutputSamps() { return 0; }
char*            VORBISgetStreamTitle() { return s_empty; }
vector<uint32_t> VORBISgetMetadataBlockPicture() { return vector<uint32_t>(); }
int32_t          VORBISFindSyncWord(unsigned char*, int32_t) { return -1; }

// ---- Opus -------------------------------------------------------------------
bool             OPUSDecoder_AllocateBuffers() { return false; }
void             OPUSDecoder_FreeBuffers() {}
int32_t          OPUSDecode(uint8_t*, int32_t*, short*) { return -1; }
uint8_t          OPUSGetChannels() { return 0; }
uint32_t         OPUSGetSampRate() { return 0; }
uint8_t          OPUSGetBitsPerSample() { return 0; }
uint32_t         OPUSGetBitRate() { return 0; }
uint16_t         OPUSGetOutputSamps() { return 0; }
uint32_t         OPUSGetAudioDataStart() { return 0; }
char*            OPUSgetStreamTitle() { return s_empty; }
vector<uint32_t> OPUSgetMetadataBlockPicture() { return vector<uint32_t>(); }
int32_t          OPUSFindSyncWord(unsigned char*, int32_t) { return -1; }

// ---- FLAC -------------------------------------------------------------------
int32_t          FLACFindSyncWord(unsigned char*, int32_t) { return -1; }
char*            FLACgetStreamTitle() { return s_empty; }
vector<uint32_t> FLACgetMetadataBlockPicture() { return vector<uint32_t>(); }
bool             FLACDecoder_AllocateBuffers(void) { return false; }
void             FLACDecoder_FreeBuffers() {}
void             FLACSetRawBlockParams(uint8_t, uint32_t, uint8_t, uint32_t, uint32_t) {}
void             FLACDecoderReset() {}
int8_t           FLACDecode(uint8_t*, int32_t*, int16_t*) { return -1; }
uint16_t         FLACGetOutputSamps() { return 0; }
uint8_t          FLACGetBitsPerSample() { return 0; }
uint8_t          FLACGetChannels() { return 0; }
uint32_t         FLACGetSampRate() { return 0; }
uint32_t         FLACGetBitRate() { return 0; }
uint32_t         FLACGetAudioDataStart() { return 0; }
uint32_t         FLACGetAudioFileDuration() { return 0; }
