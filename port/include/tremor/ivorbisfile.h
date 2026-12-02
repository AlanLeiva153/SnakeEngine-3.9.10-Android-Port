// Tremor (ivorbisfile.h) sobre libvorbis: el motor usa la API de Tremor; aqui se traduce.
#pragma once
#include <vorbis/vorbisfile.h>
#ifdef __cplusplus
extern "C" {
#endif
// Tremor: ov_read(vf, buffer, bytes, &bitstream) -> PCM 16 bits, little endian, con signo
static inline long port_tremor_ov_read(OggVorbis_File* vf, char* buffer, int length, int* bitstream)
{
	return ov_read(vf, buffer, length, 0, 2, 1, bitstream);
}
#ifdef __cplusplus
}
#endif
#define ov_read(vf, buf, len, bs) port_tremor_ov_read(vf, buf, len, bs)
