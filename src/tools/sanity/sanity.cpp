/*
SoLoud audio engine
Copyright (c) 2013-2020 Jari Komppa

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not
claim that you wrote the original software. If you use this software
in a product, an acknowledgment in the product documentation would be
appreciated but is not required.

2. Altered source versions must be plainly marked as such, and must not be
misrepresented as being the original software.

3. This notice may not be removed or altered from any source
distribution.
*/

/*********************************************************************************
*
* Testing goal is primarily for sanity checks, to verify that everything did not
* blow up due to some innocent-looking change.
*
* In some cases this means that all we're testing is that yeah, there's noise, or
* that yeah, the noise changes when we changed a parameter.
*
* Some tests against known good values can also be done, for deterministic processes.
*
**********************************************************************************/

#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <math.h>
#include <vector>

#include "soloud.h"
#include "soloud_bassboostfilter.h"
#include "soloud_biquadresonantfilter.h"
#include "soloud_bus.h"
#include "soloud_dcremovalfilter.h"
#include "soloud_echofilter.h"
#include "soloud_flangerfilter.h"
#include "soloud_lofifilter.h"
#include "soloud_monotone.h"
#include "soloud_openmpt.h"
#include "soloud_robotizefilter.h"
#include "soloud_sfxr.h"
#include "soloud_speech.h"
#include "soloud_tedsid.h"
#include "soloud_vic.h"
#include "soloud_wav.h"
#include "soloud_waveshaperfilter.h"
#include "soloud_wavstream.h"

// This option is useful while developing tests:
//#define NO_LASTKNOWN_CHECK

int errorcount = 0;
int tests = 0;
int verbose = 1;

float lastknownscratch[2048];
FILE *lastknownfile = 0;
int lastknownwrite = 0;

#define CHECK_RES(x) tests++; if ((x)) { errorcount++; printf("Error on line %d, %s(): %s\n",__LINE__,__FUNCTION__, soloud.getErrorString((x)));}
#define CHECK(x) tests++; if (!(x)) { errorcount++; printf("Error on line %d, %s(): Check \"%s\" fail\n",__LINE__,__FUNCTION__,#x);}
#define CHECK_BUF_NONZERO(x, n) tests++; { int i, zero = 1; for (i = 0; i < (n); i++) if ((x)[i] != 0) zero = 0; if (zero) { errorcount++; printf("Error on line %d, %s(): buffer not nonzero\n",__LINE__,__FUNCTION__);}}
#define CHECK_BUF_ZERO(x, n) tests++; { int i, diff = 0; for (i = 0; i < (n); i++) if ((x)[i] != 0) diff++; if (diff) { errorcount++; printf("Error on line %d, %s(): buffer not zero (%d / %d)\n",__LINE__,__FUNCTION__,diff,(n));}}
#define CHECK_BUF_DIFF(x, y, n) tests++; { int i, same = 1; for (i = 0; i < (n); i++) if (fabs((x)[i] - (y)[i]) > 0.00001) same = 0; if (same) { errorcount++; printf("Error on line %d, %s(): buffers are equal\n",__LINE__,__FUNCTION__);}}
#define CHECK_BUF_SAME(x, y, n) tests++; { int i, diff = 0; for (i = 0; i < (n); i++) if (fabs((x)[i] - (y)[i]) > 0.00001) diff++; if (diff) { errorcount++; printf("Error on line %d, %s(): buffers differ (%d / %d)\n",__LINE__,__FUNCTION__, diff, (n));}}
#define CHECK_BUF_SAME_LASTKNOWN(x, n) tests++; { int i, diff = 0, ofs = 0; float maxdiff = 0.0f; for (i = 0; i < (n); i++) { if (fabs((x)[i] - lastknownscratch[i]) > 0.00001) diff++; if (fabs((x)[i] - lastknownscratch[i]) > maxdiff) { ofs = i; maxdiff = (float)fabs((x)[i] - lastknownscratch[i]); }} if (diff) { errorcount++; printf("Error on line %d, %s(): output differs from last known (%d / %d) maxdiff %1.5f at ofs %d\n",__LINE__,__FUNCTION__, diff, (n), maxdiff, ofs);}}
#define CHECK_BUF_GTE(x, y, n) tests++; { int i, lt = 0; for (i = 0; i < (n); i++) if (fabs((x)[i]) - fabs((y)[i]) < 0) lt = 1; if (lt) { errorcount++; printf("Error on line %d, %s(): buffer %s magnitude not bigger than buffer %s \n",__LINE__,__FUNCTION__,#x, #y);}}
#define CHECKLASTKNOWN(x, n) if (lastknownwrite && lastknownfile) { fwrite((x),1,(n)*sizeof(float),lastknownfile); } else if (lastknownfile) { fread(lastknownscratch,1,(n)*sizeof(float),lastknownfile); CHECK_BUF_SAME_LASTKNOWN((x), n); }

#if defined(_MSC_VER)
#include <windows.h>

long getmsec()
{
	LARGE_INTEGER ts, freq;

	QueryPerformanceCounter(&ts);
	QueryPerformanceFrequency(&freq);
	ts.QuadPart *= 1000;
	ts.QuadPart /= freq.QuadPart;

	return (long)ts.QuadPart;
}
#else
#include <time.h>

long getmsec()
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);

	return (ts->tv_sec * 1000) + (ts->tv_nsec / 1000000)
}
#endif


void writeHeader()
{
	unsigned char buf[46] = {
		0x52, 0x49, 0x46, 0x46, // RIFF
		0xa4, 0x3e, 0x00, 0x00, // length of file - 8
		0x57, 0x41, 0x56, 0x45, // WAVE
		0x66, 0x6d, 0x74, 0x20, // fmt
		0x12, 0x00, 0x00, 0x00, // PCM block
		0x03, 0x00,             // Uncompressed PCM, float
		0x02, 0x00,             // Channels (stereo)
		0x44, 0xac, 0x00, 0x00, // 44100Hz
		0x20, 0x62, 0x05, 0x00, // 44100*8=352800 bytes per sec
		0x08, 0x00,             // Number of bytes per sample for all channels
		0x20, 0x00,             // Bits per channel (32)
		0x00, 0x00,             // 0 bytes of extension
		0x64, 0x61, 0x74, 0x61, // data
		0x80, 0x3e, 0x00, 0x00  // bytes of data
		// 46 bytes up to this point
	};
	int *flen = (int*)(buf + 4);
	int *dlen = (int*)(buf + 42);
	if (!lastknownfile || !lastknownwrite)
		return;
	int len = ftell(lastknownfile);
	*flen = len - 8;
	*dlen = len - 46;
	fseek(lastknownfile, 0, SEEK_SET);
	fwrite(buf, 1, 46, lastknownfile);
}

void generateTestWave(SoLoud::Wav &aWav)
{
	unsigned char buf[16044] = { 
		0x52, 0x49, 0x46, 0x46, // RIFF
		0xa4, 0x3e, 0x00, 0x00, // length of file - 8
		0x57, 0x41, 0x56, 0x45, // WAVE
		0x66, 0x6d, 0x74, 0x20, // fmt
		0x10, 0x00, 0x00, 0x00, // PCM block
		0x01, 0x00,             // Uncompressed PCM
		0x01, 0x00,             // Channels (mono)
		0x40, 0x1f, 0x00, 0x00, // 8000Hz
		0x40, 0x1f, 0x00, 0x00, // 8000 bytes per sec
		0x01, 0x00,             // Number of bytes per sample for all channels
		0x08, 0x00,             // Bits per channel
		0x64, 0x61, 0x74, 0x61, // data
		0x80, 0x3e, 0x00, 0x00, // bytes of data
		// 44 bytes up to this point
	};
	unsigned int buflen = sizeof(buf);
	int i;
	for (i = 0; i < 16000; i++)
	{
		buf[i + 44] = ((i&1)?1:-1)*(char)((sin(i*i * 0.000001) * 0x7f) + i);
	}
	aWav.loadMem(buf, buflen, true, false);
}

void printinfo(const char * format, ...)
{
	if (!verbose)
		return;
	va_list args;
	va_start(args, format);
	vprintf(format, args);
	va_end(args);
}

// Some info tests
//
// Soloud.init
// Soloud.deinit
// Soloud.getVersion
// Soloud.getErrorString
// Soloud.getBackendId
// Soloud.getBackendString
// Soloud.getBackendChannels
// Soloud.getBackendSamplerate
// Soloud.getBackendBufferSize
// Soloud.mix
// Soloud.mixSigned16
// Prg.rand
// Prg.srand
// wav.getLength
void testMisc()
{
	float scratch[2048];
	short scratch_i16[2048];
	SoLoud::result res;
	SoLoud::Soloud soloud;
	res = soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, SoLoud::Soloud::NULLDRIVER);
	CHECK_RES(res);
	SoLoud::Wav wav;
	generateTestWave(wav);
	CHECK(wav.getLength() != 0);
	int ver = soloud.getVersion();
	CHECK(ver == SOLOUD_VERSION);
	printinfo("SoLoud version %d\n", ver);
	CHECK(soloud.getErrorString(0) != 0);
	printinfo("Backend %d: %s, %d channels, %d samplerate, %d buffersize\n",
		soloud.getBackendId(),
		soloud.getBackendString(),
		soloud.getBackendChannels(),
		soloud.getBackendSamplerate(),
		soloud.getBackendBufferSize());
	CHECK(soloud.getBackendId() != 0);
	CHECK(soloud.getBackendString() != 0);
	CHECK(soloud.getBackendChannels() != 0);
	CHECK(soloud.getBackendSamplerate() != 0);
	CHECK(soloud.getBackendBufferSize() != 0);

	soloud.mix(scratch, 1000);
	soloud.mixSigned16(scratch_i16, 1000);
	CHECK_BUF_ZERO(scratch, 2000);
	CHECK_BUF_ZERO(scratch_i16, 2000);
	soloud.play(wav);
	soloud.mix(scratch, 1000);
	soloud.mixSigned16(scratch_i16, 1000);
	CHECK_BUF_NONZERO(scratch, 2000);
	CHECK_BUF_NONZERO(scratch_i16, 2000);

	SoLoud::Misc::Prg prg;
	prg.srand(0x1337);
	int a = prg.rand();
	prg.srand(0x1337);
	int b = prg.rand();
	CHECK(a == b);
	a = 0;
	int prev = prg.rand();
	for (b = 0; b < 100; b++)
	{
		int next = prg.rand();
		if (prev != next)
			a = 1;
		prev = next;
	}
	CHECK(a == 1);

	soloud.deinit();
}

// Test parameter getters
//
// Soloud.getFilterParameter
// Soloud.getStreamTime
// Soloud.getPause
// Soloud.getVolume
// Soloud.getOverallVolume
// Soloud.getPan
// Soloud.getSamplerate
// Soloud.getProtectVoice
// Soloud.getActiveVoiceCount
// Soloud.getVoiceCount
// Soloud.isValidVoiceHandle
// Soloud.getRelativePlaySpeed
// Soloud.getPostClipScaler
// Soloud.getGlobalVolume
// Soloud.getMaxActiveVoiceCount
// Soloud.setMaxActiveVoiceCount
// Soloud.getLooping
// Soloud.get3dSoundSpeed
void testGetters()
{
	float scratch[2048];
	SoLoud::result res;
	SoLoud::Soloud soloud; 
	SoLoud::Sfxr sfxr;
	SoLoud::BiquadResonantFilter filter;
	res = soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, SoLoud::Soloud::NULLDRIVER);
	CHECK_RES(res);
	res = sfxr.loadPreset(4, 0);
	CHECK_RES(res);
	sfxr.setFilter(0, &filter);

	CHECK(soloud.getActiveVoiceCount() == 0);
	CHECK(soloud.getVoiceCount() == 0);

	CHECK(soloud.isValidVoiceHandle((SoLoud::handle)0xbaadf00d) == 0);
	int h = soloud.play(sfxr);
	CHECK(soloud.isValidVoiceHandle(h));
	
	CHECK(soloud.getActiveVoiceCount() == 1);
	CHECK(soloud.getVoiceCount() == 1);

	float v_in, v_out;
	v_in = 0.7447f;
	soloud.setFilterParameter(h, 0, 0, v_in);
	v_out = soloud.getFilterParameter(h, 0, 0);
	CHECK(fabs(v_in - v_out) < 0.00001);
	
	CHECK(soloud.getStreamTime(h) < 0.00001);
	soloud.mix(scratch, 1000);
	CHECK(soloud.getStreamTime(h) > 0.00001);
	
	CHECK(soloud.getPause(h) == 0);
	soloud.setPause(h, true);
	CHECK(soloud.getPause(h) != 0);

	float oldvol = soloud.getOverallVolume(h);
	soloud.setVolume(h, v_in);
	v_out = soloud.getVolume(h);
	CHECK(fabs(v_in - v_out) < 0.00001);
	CHECK(fabs(oldvol - v_out) > 0.00001);

	soloud.setPan(h, v_in);
	CHECK(fabs(v_in - soloud.getPan(h)) < 0.00001);

	soloud.setSamplerate(h, v_in);
	CHECK(fabs(v_in - soloud.getSamplerate(h)) < 0.00001);

	CHECK(soloud.getProtectVoice(h) == 0);
	soloud.setProtectVoice(h, true);
	CHECK(soloud.getProtectVoice(h) != 0);

	soloud.setRelativePlaySpeed(h, v_in);
	CHECK(fabs(v_in - soloud.getRelativePlaySpeed(h)) < 0.00001);

	soloud.setPostClipScaler(v_in);
	CHECK(fabs(v_in - soloud.getPostClipScaler()) < 0.00001);

	soloud.setGlobalVolume(v_in);
	CHECK(fabs(v_in - soloud.getGlobalVolume()) < 0.00001);

	CHECK(soloud.getLooping(h) == 0);
	soloud.setLooping(h, true);
	CHECK(soloud.getLooping(h) != 0);

	CHECK(soloud.getMaxActiveVoiceCount() > 0);
	soloud.setMaxActiveVoiceCount(123);
	CHECK(soloud.getMaxActiveVoiceCount() == 123);

	soloud.set3dSoundSpeed(123);
	CHECK(soloud.get3dSoundSpeed() == 123);

	soloud.deinit();
}

// Visualization API tests
//
// Soloud.setVisualizationEnable
// Soloud.calcFFT
// Soloud.getWave
// Soloud.getApproximateVolume
// Bus.setVisualizationEnable
// Bus.calcFFT
// Bus.getWave
// Bus.getApproximateVolume
void testVis()
{
	float scratch[2048];
	SoLoud::result res;
	SoLoud::Soloud soloud; 
	SoLoud::Sfxr sfxr;
	SoLoud::Bus bus;
	res = soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, SoLoud::Soloud::NULLDRIVER);
	CHECK_RES(res);
	res = sfxr.loadPreset(4, 0);
	CHECK_RES(res);

	int bush = soloud.play(bus);
	int h = bus.play(sfxr);
	soloud.setVisualizationEnable(true);
	bus.setVisualizationEnable(true);

	soloud.mix(scratch, 1000);
	float approxvol = soloud.getApproximateVolume(0);
	CHECK(approxvol != 0);

	float *w = soloud.getWave();
	CHECK(w != NULL);
	if (w)
	{
		int i;
		int nonzero = 0;
		for (i = 0; i < 256; i++)
			if (w[i] != 0)
				nonzero = 1;
		CHECK(nonzero != 0);
	}

	approxvol = bus.getApproximateVolume(0);
	CHECK(approxvol != 0);

	w = bus.getWave();
	CHECK(w != NULL);
	if (w)
	{
		int i;
		int nonzero = 0;
		for (i = 0; i < 256; i++)
			if (w[i] != 0)
				nonzero = 1;
		CHECK(nonzero != 0);
	}

	w = soloud.calcFFT();
	CHECK(w != NULL);
	if (w)
	{
		int i;
		int nonzero = 0;
		for (i = 0; i < 256; i++)
			if (w[i] != 0)
				nonzero = 1;
		CHECK(nonzero != 0);
	}

	w = bus.calcFFT();
	CHECK(w != NULL);
	if (w)
	{
		int i;
		int nonzero = 0;
		for (i = 0; i < 256; i++)
			if (w[i] != 0)
				nonzero = 1;
		CHECK(nonzero != 0);
	}

	soloud.deinit();
}

// Test various play-related calls
// 
// Soloud.play
// Soloud.playClocked
// Soloud.playBackground
// Soloud.seek
// Soloud.stop
// Soloud.stopAll
// Soloud.stopAudioSource
// Bus.play
// Bus.playClocked
// Soloud.setDelaySamples
// Bus.setChannels
// Soloud.setProtectVoice
void testPlay()
{
	float scratch[2048];
	float ref[2048];
	SoLoud::result res;
	SoLoud::Soloud soloud; 
	SoLoud::Wav wav;
	SoLoud::Bus bus;
	generateTestWave(wav);
	res = soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, SoLoud::Soloud::NULLDRIVER);
	CHECK_RES(res);

	int h = soloud.play(wav);
	soloud.mix(ref, 1000);
	CHECKLASTKNOWN(ref, 2000);
	CHECK_BUF_NONZERO(ref, 2000);
	soloud.stop(h);
	soloud.mix(scratch, 1000);
	CHECK_BUF_ZERO(scratch, 2000);
	h = soloud.play(wav);
	soloud.stopAudioSource(wav);
	soloud.mix(scratch, 1000);
	CHECK_BUF_ZERO(scratch, 2000);
	h = soloud.play(wav);
	soloud.stopAll();
	soloud.mix(scratch, 1000);
	CHECK_BUF_ZERO(scratch, 2000);

	h = soloud.playClocked(0.01, wav);
	soloud.stopAll();
	h = soloud.playClocked(0.015, wav);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_NONZERO(scratch, 2000);
	CHECK_BUF_DIFF(scratch, ref, 2000);
	soloud.stopAll();

	h = soloud.play(wav,1,0,true);
	soloud.setDelaySamples(h, 10);
	soloud.setPause(h, false);
	soloud.mix(scratch, 1000);
	CHECK_BUF_SAME(scratch + 20, ref, 2000-20);
	soloud.stopAll();

	/*
	// Not a bug, but a feature of the linear resampler.
	soloud.play(bus);
	h = bus.play(wav);
	soloud.mix(scratch, 1000);
	CHECK_BUF_SAME(scratch, ref, 2000); // TODO: fails, seems to offset by a sample when played through bus.
	soloud.stopAll();
	*/

	soloud.play(bus);
	h = bus.playClocked(0.01, wav);
	soloud.stopAll();
	soloud.play(bus);
	h = bus.playClocked(0.015, wav);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_NONZERO(scratch, 2000);
	CHECK_BUF_DIFF(scratch, ref, 2000);
	soloud.stopAll();

	bus.setChannels(1);
	soloud.play(bus);
	h = bus.play(wav);
	soloud.mix(scratch, 1000);
	CHECK_BUF_NONZERO(scratch, 2000);
	CHECKLASTKNOWN(scratch, 2000);
	soloud.stopAll();

	bus.setChannels(2);
	soloud.play(bus);
	h = bus.play(wav);
	soloud.mix(scratch, 1000);
	CHECK_BUF_NONZERO(scratch, 2000);
	CHECKLASTKNOWN(scratch, 2000);
	soloud.stopAll();

	bus.setChannels(4);
	soloud.play(bus);
	h = bus.play(wav);
	soloud.mix(scratch, 1000);
	CHECK_BUF_NONZERO(scratch, 2000);
	CHECKLASTKNOWN(scratch, 2000);
	soloud.stopAll();

	bus.setChannels(6);
	soloud.play(bus);
	h = bus.play(wav);
	soloud.mix(scratch, 1000);
	CHECK_BUF_NONZERO(scratch, 2000);
	CHECKLASTKNOWN(scratch, 2000);
	soloud.stopAll();

	h = soloud.play(wav);
	soloud.seek(h, 0.1);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_NONZERO(scratch, 2000);
	CHECK_BUF_DIFF(scratch, ref, 2000);
	soloud.stopAll();
	
	h = soloud.playBackground(wav);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_NONZERO(scratch, 2000);
	CHECK_BUF_GTE(scratch, ref, 2000);

	h = soloud.play(wav, 0.5f);
	int i;
	for (i = 0; i < 3000; i++)
		soloud.play(wav, 1.0f);
	CHECK(soloud.isValidVoiceHandle(h) == 0);
	soloud.stopAll();

	h = soloud.play(wav, 0.5f);
	soloud.setProtectVoice(h, true);
	for (i = 0; i < 3000; i++)
		soloud.play(wav, 1.0f);
	CHECK(soloud.isValidVoiceHandle(h) != 0);
	soloud.stopAll();


	soloud.deinit();
}


class customAttenuatorCollider : public SoLoud::AudioCollider, public SoLoud::AudioAttenuator
{
public:
	virtual float collide(SoLoud::Soloud *aSoloud, SoLoud::AudioSourceInstance3dData *aAudioInstance3dData, int aUserData)
	{
		return 0.5f;
	}
	virtual float attenuate(float aDistance, float aMinDistance, float aMaxDistance, float aRolloffFactor)
	{
		return 0.5f;
	}
};

// Mixer integration test: two signals meeting on the same parent bus.
//
// One signal plays directly on the parent bus; the other plays through a child
// bus that has a different channel count than the parent and the root output.
// The tests read individual channel samples so they can attribute every
// contribution to a specific path. This means a mixer bug that swaps or
// rescales a path is caught even when the two paths happen to cancel on the
// summed level.
//
// Soloud.play
// Soloud.mix
// Soloud.fadeVolume
// Soloud.setPostClipScaler
// Bus.play
// Bus.setChannels

// Pan weights used by Soloud::setVoicePan_internal for a stereo target:
// channel volume = cos/sin((pan+1)*pi/4).
static double mixerPanL(double aPan)
{
	return cos((aPan + 1) * M_PI / 4);
}

static double mixerPanR(double aPan)
{
	return sin((aPan + 1) * M_PI / 4);
}

// cos(pi/4): weight of one 2-channel pan pair when pan is centered. A parent
// bus played with default pan on a 2-channel root gets this on both channels.
static const double MIXER_SQRT1_2 = 0.70710678118654752440;

// Load a mono wave that is silent except for [aBegin, aEnd).
static void mixerLoadWindow(SoLoud::Wav &aWav, unsigned int aFrames,
	unsigned int aBegin, unsigned int aEnd, float aAmp)
{
	std::vector<float> data(aFrames, 0.0f);
	unsigned int i;
	for (i = aBegin; i < aEnd && i < aFrames; i++)
		data[i] = aAmp;
	aWav.loadRawWave(data.data(), aFrames, 44100.0f, 1, true, false);
	aWav.setLooping(false);
}

// Load a mono wave with rectangular pulses of aLength samples, starting at
// aFirst and repeating every aPeriod samples.
static void mixerLoadPulses(SoLoud::Wav &aWav, unsigned int aFrames,
	unsigned int aFirst, unsigned int aPeriod, unsigned int aLength, float aAmp)
{
	std::vector<float> data(aFrames, 0.0f);
	unsigned int i, k;
	for (i = aFirst; i < aFrames; i += aPeriod)
		for (k = 0; k < aLength && i + k < aFrames; k++)
			data[i + k] = aAmp;
	aWav.loadRawWave(data.data(), aFrames, 44100.0f, 1, true, false);
	aWav.setLooping(false);
}

// Per-channel content of a mono source expanded into a child bus with
// aChannels channels, before that bus is expanded into its parent. Mirrors
// the 1->N cases of Soloud::panAndExpand for a pan-ramped voice at unity
// volume; the steady-state values are what the tests measure.
static void mixerBusSourceChannels(unsigned int aChannels, double aAmp,
	double aPan, double aOut[8])
{
	int i;
	for (i = 0; i < 8; i++)
		aOut[i] = 0;
	double l = mixerPanL(aPan);
	double r = mixerPanR(aPan);
	switch (aChannels)
	{
	case 1:
		aOut[0] = aAmp * l;
		break;
	case 2:
		aOut[0] = aAmp * l;
		aOut[1] = aAmp * r;
		break;
	case 4:
		aOut[0] = aAmp * l;
		aOut[1] = aAmp * r;
		aOut[2] = aAmp;
		aOut[3] = aAmp;
		break;
	case 6:
		aOut[0] = aAmp * l;
		aOut[1] = aAmp * r;
		aOut[2] = aOut[3] = aOut[4] = aOut[5] = aAmp;
		break;
	case 8:
		aOut[0] = aAmp * l;
		aOut[1] = aAmp * r;
		aOut[2] = aOut[3] = aOut[4] = aOut[5] = aOut[6] = aOut[7] = aAmp;
		break;
	}
}

// Downmix a child bus with aChannels channels into its 2-channel parent.
// Mirrors the N->2 cases of Soloud::panAndExpand.
static void mixerBusDownTo2(unsigned int aChannels, const double aIn[8],
	double &aL, double &aR)
{
	switch (aChannels)
	{
	case 1:
		aL = aIn[0];
		aR = aIn[0];
		break;
	case 2:
		aL = aIn[0];
		aR = aIn[1];
		break;
	case 4:
		aL = 0.5 * (aIn[0] + aIn[2]);
		aR = 0.5 * (aIn[1] + aIn[3]);
		break;
	case 6:
		aL = 0.3 * (aIn[0] + aIn[2] + aIn[3] + aIn[4]);
		aR = 0.3 * (aIn[1] + aIn[2] + aIn[3] + aIn[5]);
		break;
	case 8:
		aL = 0.2 * (aIn[0] + aIn[2] + aIn[3] + aIn[4] + aIn[6]);
		aR = 0.2 * (aIn[1] + aIn[2] + aIn[3] + aIn[5] + aIn[7]);
		break;
	}
}

// Expected steady root output of the direct path: source -> 2-channel parent
// (pan weights) -> 2-channel root at default pan.
static void mixerExpectDirect(double aAmp, double aVol, double aPan,
	double &aL, double &aR)
{
	aL = MIXER_SQRT1_2 * aAmp * aVol * mixerPanL(aPan);
	aR = MIXER_SQRT1_2 * aAmp * aVol * mixerPanR(aPan);
}

// Expected steady root output of the child-bus path: source -> child bus ->
// parent bus (bus voice volume/pan) -> root at default pan.
static void mixerExpectChild(unsigned int aChannels, double aAmp, double aVol,
	double aPan, double aBusVol, double aBusPan, double &aL, double &aR)
{
	double c[8];
	mixerBusSourceChannels(aChannels, aAmp * aVol, aPan, c);
	double pl, pr;
	mixerBusDownTo2(aChannels, c, pl, pr);
	aL = MIXER_SQRT1_2 * pl * aBusVol * mixerPanL(aBusPan);
	aR = MIXER_SQRT1_2 * pr * aBusVol * mixerPanR(aBusPan);
}

// Index of the largest-|sample| on aChannel in [aFrom, aTo); returns -1 if the
// window holds a pure zero. aValue gets the signed sample.
static int mixerPeak(const std::vector<float> &aBuf, unsigned int aFrames,
	unsigned int aChannel, unsigned int aFrom, unsigned int aTo, float &aValue)
{
	int best = -1;
	float bestAbs = 0.0f;
	unsigned int i;
	for (i = aFrom; i < aTo && i < aFrames; i++)
	{
		float v = aBuf[2 * i + aChannel];
		if (fabsf(v) > bestAbs)
		{
			bestAbs = fabsf(v);
			best = (int)i;
		}
	}
	aValue = best >= 0 ? aBuf[2 * best + aChannel] : 0.0f;
	return best;
}

// Run the three mixer bus-path scenarios described above.
void testMixBusPaths()
{
	int childCounts[5] = { 1, 2, 4, 6, 8 };
	int ci;

	// Part 1: gain and pan of each path, read per channel.
	//
	// Both paths are time-multiplexed: the direct voice is audible only in one
	// window and the child source only in another, so each window isolates one
	// path on each output channel. The two paths use different amplitudes,
	// volumes and pans, and the child bus uses every legal channel count.
	for (ci = 0; ci < 5; ci++)
	{
		unsigned int childChannels = (unsigned int)childCounts[ci];
		double dAmp = 0.55, dVol = 0.70, dPan = -0.42;
		double cAmp = 0.45, cVol = 0.80, cPan = 0.33;
		double bVol = 0.90, bPan = -0.61;
		const unsigned int frames = 6144;
		std::vector<float> buf(2 * frames, 0.0f);

		SoLoud::Soloud soloud;
		SoLoud::Bus parent, child;
		SoLoud::Wav direct, throughChild;
		SoLoud::result res = soloud.init(0, SoLoud::Soloud::NULLDRIVER, 44100);
		CHECK_RES(res);
		soloud.setPostClipScaler(1.0f);
		res = child.setChannels(childChannels);
		CHECK_RES(res);

		mixerLoadWindow(direct, frames, 512, 2560, (float)dAmp);
		mixerLoadWindow(throughChild, frames, 3072, 5120, (float)cAmp);

		soloud.play(parent, 1.0f, 0.0f);
		parent.play(direct, (float)dVol, (float)dPan);
		parent.play(child, (float)bVol, (float)bPan);
		child.play(throughChild, (float)cVol, (float)cPan);

		unsigned int done = 0;
		while (done < frames)
		{
			unsigned int n = 512;
			if (done + n > frames)
				n = frames - done;
			soloud.mix(buf.data() + 2 * done, n);
			done += n;
		}
		soloud.deinit();

		unsigned int fd = 1500; // inside the direct window
		unsigned int fc = 4000; // inside the child window

		double eDL, eDR, eCL, eCR;
		mixerExpectDirect(dAmp, dVol, dPan, eDL, eDR);
		mixerExpectChild(childChannels, cAmp, cVol, cPan, bVol, bPan, eCL, eCR);

		double tol = 1e-5;
		CHECK(fabs(buf[2 * fd] - eDL) < tol);
		CHECK(fabs(buf[2 * fd + 1] - eDR) < tol);
		CHECK(fabs(buf[2 * fc] - eCL) < tol);
		CHECK(fabs(buf[2 * fc + 1] - eCR) < tol);

		// The two paths must be distinguishable on at least one channel, and
		// the silent gap must stay silent. Both guard against a mixer that
		// smears or swaps path contributions.
		CHECK(fabs(buf[2 * fd] - buf[2 * fc]) > 0.01 ||
			fabs(buf[2 * fd + 1] - buf[2 * fc + 1]) > 0.01);
		CHECK(fabs(buf[2 * 100]) < 1e-6 && fabs(buf[2 * 100 + 1]) < 1e-6);
	}

	// Part 2: two paths that cancel on the summed level must each be correct.
	//
	// Both paths are centered and carry equal magnitude with opposite sign, so
	// the parent bus output sums to zero on both channels. A test that only
	// looked at the sum would accept a mixer that dropped either path, or
	// inverted both. Running each path alone pins down both contributions and
	// also checks that the mixer is linear.
	{
		const unsigned int frames = 6144;
		const unsigned int f = 3000; // inside the audible window
		// Direct: mono amp 0.5, vol 0.8, pan 0 -> 0.7071*0.5*0.8*0.7071 = 0.2 per channel.
		double expected = MIXER_SQRT1_2 * 0.5 * 0.8 * MIXER_SQRT1_2;
		// Child: mono amp 0.5*sqrt2, vol 0.8, center inside a 2-channel bus, bus
		// voice at vol 1, pan 0 and opposite sign -> -0.2 per channel.
		double childAmp = -0.5 * 1.4142135623730951;

		std::vector<float> combined(2 * frames, 0.0f);
		std::vector<float> directOnly(2 * frames, 0.0f);
		std::vector<float> childOnly(2 * frames, 0.0f);

		int which;
		for (which = 0; which < 3; which++)
		{
			SoLoud::Soloud soloud;
			SoLoud::Bus parent, child;
			SoLoud::Wav direct, throughChild;
			SoLoud::result res = soloud.init(0, SoLoud::Soloud::NULLDRIVER, 44100);
			CHECK_RES(res);
			soloud.setPostClipScaler(1.0f);
			res = child.setChannels(2);
			CHECK_RES(res);

			mixerLoadWindow(direct, frames, 512, 5120, 0.5f);
			mixerLoadWindow(throughChild, frames, 512, 5120, (float)childAmp);

			soloud.play(parent, 1.0f, 0.0f);
			if (which != 1)
				parent.play(direct, 0.8f, 0.0f);
			if (which != 0)
			{
				parent.play(child, 1.0f, 0.0f);
				child.play(throughChild, 0.8f, 0.0f);
			}

			std::vector<float> *dst = (which == 2) ? &combined : (which == 0 ? &directOnly : &childOnly);
			unsigned int done = 0;
			while (done < frames)
			{
				unsigned int n = 512;
				if (done + n > frames)
					n = frames - done;
				soloud.mix(dst->data() + 2 * done, n);
				done += n;
			}
			soloud.deinit();
		}

		CHECK(fabs(combined[2 * f]) < 1e-6);
		CHECK(fabs(combined[2 * f + 1]) < 1e-6);
		CHECK(fabs(directOnly[2 * f] - expected) < 1e-5);
		CHECK(fabs(directOnly[2 * f + 1] - expected) < 1e-5);
		CHECK(fabs(childOnly[2 * f] + expected) < 1e-5);
		CHECK(fabs(childOnly[2 * f + 1] + expected) < 1e-5);
		CHECK(fabs(combined[2 * f] - (directOnly[2 * f] + childOnly[2 * f])) < 1e-6);
		CHECK(fabs(combined[2 * f + 1] - (directOnly[2 * f + 1] + childOnly[2 * f + 1])) < 1e-6);
	}

	// Part 3: fading the child bus volume mid-play, and changing the offline
	// read chunk boundaries.
	//
	// Direct: mono pulse train at a fixed offset, hard left.
	// Child : mono pulse train at a different, fixed offset, hard right, played
	//         through a 1-channel bus (a different channel count from the
	//         2-channel parent and root).
	// The child bus voice volume is faded mid-stream. For every chunk size the
	// direct pulses must keep their exact gain and sample position, the child
	// pulses must keep their sample positions, and the two paths must keep the
	// same relative offset. After the fade settles, the child gain must be the
	// faded gain. This catches a mixer whose fade or block bookkeeping shifts
	// the two paths relative to each other.
	{
		const unsigned int pulsePeriod = 4096;
		const unsigned int pulseLength = 8;
		const unsigned int firstDirect = 300;
		const unsigned int firstChild = 1300;
		const unsigned int fadeFrame = 8192;
		const double fadeTime = 16384.0 / 44100.0;
		const float fadeTo = 0.25f;
		const unsigned int fadeSamples = 16384;
		const unsigned int frames = fadeFrame + fadeSamples + 8 * pulsePeriod + 4096;

		// Direct: amp 0.8, vol 0.9, pan -1 -> left-only. On the 2-channel parent
		// that is 0.8*0.9=0.72 on the left pan weight, times sqrt(1/2) into root.
		double directGain = MIXER_SQRT1_2 * 0.8 * 0.9;
		// Child source: amp 0.7, vol 0.85, center in a 1-channel bus -> content
		// 0.7*0.85*0.7071; bus voice hard right -> right channel; root factor sqrt(1/2).
		double childGain = 0.7 * 0.85 * MIXER_SQRT1_2 * MIXER_SQRT1_2;
		double fadedGain = childGain * fadeTo;

		unsigned int blocks[11] = { 1, 2, 3, 5, 17, 64, 256, 512, 1024, 2048, 4096 };
		int nb = 11;

		// Reference impulse layout, taken from the first (finest) chunk size and
		// shared by all others.
		std::vector<int> refDirectPos;
		std::vector<int> refChildPos;
		int refLag = -1;
		int refLastFull = -1;
		int refFirstAtt = -1;

		int kb;
		for (kb = 0; kb < nb; kb++)
		{
			unsigned int block = blocks[kb];
			std::vector<float> fadeOut(2 * frames, 0.0f);
			std::vector<float> steadyOut(2 * frames, 0.0f);

			int run;
			for (run = 0; run < 2; run++)
			{
				bool doFade = (run == 1);
				SoLoud::Soloud soloud;
				SoLoud::Bus parent, child;
				SoLoud::Wav direct, throughChild;
				SoLoud::result res = soloud.init(0, SoLoud::Soloud::NULLDRIVER, 44100);
				CHECK_RES(res);
				soloud.setPostClipScaler(1.0f);
				res = child.setChannels(1);
				CHECK_RES(res);

				mixerLoadPulses(direct, frames + 8192, firstDirect, pulsePeriod, pulseLength, 0.8f);
				mixerLoadPulses(throughChild, frames + 8192, firstChild, pulsePeriod, pulseLength, 0.7f);

				soloud.play(parent, 1.0f, 0.0f);
				parent.play(direct, 0.9f, -1.0f);
				SoLoud::handle busHandle = parent.play(child, 1.0f, 1.0f);
				child.play(throughChild, 0.85f, 0.0f);

				std::vector<float> *dst = doFade ? &fadeOut : &steadyOut;
				unsigned int done = 0;
				bool faded = false;
				while (done < frames)
				{
					unsigned int n = block;
					// End the read that straddles the fade frame exactly at the
					// fade frame, so the fade is issued at the same absolute
					// sample for every chunk size. Only the reads after that
					// point differ between the runs.
					if (!faded && done < fadeFrame && done + n > fadeFrame)
						n = fadeFrame - done;
					if (!faded && done == fadeFrame)
					{
						if (doFade)
							soloud.fadeVolume(busHandle, fadeTo, fadeTime);
						faded = true;
					}
					if (done + n > frames)
						n = frames - done;
					soloud.mix(dst->data() + 2 * done, n);
					done += n;
				}
				soloud.deinit();
			}

			// Direct path: bit-identical with and without the child-bus fade.
			// Fading a child bus must not perturb the signal that plays directly
			// on the parent. (The direct pulse gains themselves are checked
			// below, since the direct signal is a pulse train, not DC.)
			double maxFadeDelta = 0.0;
			unsigned int i;
			for (i = 0; i < frames; i++)
			{
				double d = fabs(fadeOut[2 * i] - steadyOut[2 * i]);
				if (d > maxFadeDelta) maxFadeDelta = d;
			}
			CHECK(maxFadeDelta < 1e-6);

			// Direct impulses: same sample positions and full gain on every run.
			bool posOk = true;
			unsigned int pos;
			int index = 0;
			for (pos = firstDirect; pos + pulseLength < frames; pos += pulsePeriod, index++)
			{
				float vSteady, vFade;
				int pSteady = mixerPeak(steadyOut, frames, 0, pos, pos + pulsePeriod, vSteady);
				int pFade = mixerPeak(fadeOut, frames, 0, pos, pos + pulsePeriod, vFade);
				if (fabsf(vFade - (float)directGain) > 1e-6f)
					posOk = false;
				if (index >= (int)refDirectPos.size())
					refDirectPos.push_back(pSteady);
				else if (refDirectPos[index] != pSteady || pFade != pSteady)
					posOk = false;
			}

			// Child impulses: same sample positions on every run, full gain before
			// the fade and faded gain once the fade has definitely completed for
			// this chunk size. The direct<->child offset must stay constant, and
			// the set of child pulses the fade touches must not depend on the
			// chunk boundaries.
			index = 0;
			int lastFullIndex = -1;
			int firstAttenuatedIndex = -1;
			{
				bool mono = true;
				float prev = 1e9f;
				for (pos = firstChild; pos + pulseLength < frames; pos += pulsePeriod, index++)
				{
					float vSteady, vFade;
					int pSteady = mixerPeak(steadyOut, frames, 1, pos, pos + pulsePeriod, vSteady);
					int pFade = mixerPeak(fadeOut, frames, 1, pos, pos + pulsePeriod, vFade);
					if (index >= (int)refChildPos.size())
						refChildPos.push_back(pSteady);
					else if (refChildPos[index] != pSteady || pFade != pSteady)
						posOk = false;

					if (index == 0)
					{
						int thisLag = pSteady - refDirectPos[0];
						if (refLag < 0)
							refLag = thisLag;
						else if (thisLag != refLag)
							posOk = false;
					}

					if (pos + pulseLength <= fadeFrame)
					{
						if (fabsf(vFade - (float)childGain) > 1e-6f)
							posOk = false;
					}
					if (pos >= fadeFrame + fadeSamples + block + pulseLength)
					{
						if (fabsf(vFade - (float)fadedGain) > 1e-6f)
							posOk = false;
					}

					// Classify this child pulse as still at full gain or already
					// fading. The boundary between the two must land on the same
					// pulse index regardless of chunk size.
					if (fabsf(vFade - (float)childGain) < 1e-4f)
						lastFullIndex = index;
					else if (firstAttenuatedIndex < 0)
						firstAttenuatedIndex = index;

					// The child envelope never rises during the fade.
					if (vFade > prev + 1e-4f)
						mono = false;
					prev = vFade;
				}
				CHECK(mono);
			}
			CHECK(posOk);

			// Record (first chunk size) and verify (all others) where the fade
			// starts to bite in pulse-index space.
			if (kb == 0)
			{
				refLastFull = lastFullIndex;
				refFirstAtt = firstAttenuatedIndex;
			}
			else
			{
				CHECK(lastFullIndex == refLastFull);
				CHECK(firstAttenuatedIndex == refFirstAtt);
			}
		}
	}
}

// Test various 3d functions
//
// Soloud.play3d
// Soloud.play3dClocked
// Bus.play3d
// Bus.play3dClocked
// Soloud.set3dListenerParameters
// Soloud.set3dListenerPosition
// Soloud.set3dListenerAt
// Soloud.set3dListenerUp
// Soloud.set3dListenerVelocity
// Soloud.set3dSourceParameters
// Soloud.set3dSourcePosition
// Soloud.set3dSourceVelocity
// Soloud.set3dSourceMinMaxDistance
// Soloud.set3dSourceAttenuation
// Soloud.set3dSourceDopplerFactor
// Wav.set3dMinMaxDistance
// Wav.set3dAttenuation
// Wav.set3dDopplerFactor
// Wav.set3dListenerRelative
// Wav.set3dDistanceDelay
// Wav.set3dCollider
// Wav.set3dAttenuator
// Soloud.update3dAudio
// Soloud.setSpeakerPosition
// Soloud.getSpeakerPosition
// Soloud.set3dSoundSpeed
// Wav.setInaudibleBehavior
// Soloud.setInaudibleBehavior
void test3d()
{
	customAttenuatorCollider customAC;
	float scratch[2048];
	float ref[2048];
	SoLoud::result res;
	SoLoud::Soloud soloud;
	SoLoud::Bus bus;
	SoLoud::Wav wav;
	generateTestWave(wav);
	res = soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, SoLoud::Soloud::NULLDRIVER);
	CHECK_RES(res);
	soloud.set3dListenerParameters(0, 5, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0);
	soloud.set3dSoundSpeed(343);
	soloud.setSpeakerPosition(0, 2, 0, 1);
	soloud.setSpeakerPosition(0, -2, 0, 1);
	wav.set3dMinMaxDistance(1, 200);
	wav.set3dAttenuation(SoLoud::AudioSource::EXPONENTIAL_DISTANCE, 0.5);
	soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(ref, 1000);
	CHECK_BUF_NONZERO(ref, 2000);
	CHECKLASTKNOWN(ref, 2000);
	soloud.stopAll();

	soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_SAME(ref, scratch, 2000);
	soloud.stopAll();

	wav.set3dAttenuation(SoLoud::AudioSource::EXPONENTIAL_DISTANCE, 0.25);
	soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	wav.set3dAttenuation(SoLoud::AudioSource::EXPONENTIAL_DISTANCE, 0.5);

	wav.set3dMinMaxDistance(1, 20);
	soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	wav.set3dMinMaxDistance(1, 200);

	soloud.play3dClocked(0.01f, wav, 10, 20, 30, 1, 1, 1);
	soloud.stopAll();
	soloud.play3dClocked(0.02f, wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	CHECK_BUF_NONZERO(scratch, 2000);
	soloud.stopAll();

	soloud.set3dSoundSpeed(34);
	soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	soloud.set3dSoundSpeed(343);

	soloud.set3dListenerParameters(1, 1, 1, 0, 1, 0, 1, 0, 0, 1, 0, 0);
	soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	soloud.set3dListenerParameters(0, 5, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0);

	soloud.set3dListenerPosition(1, 2, 3);
	soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	soloud.set3dListenerParameters(0, 5, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0);

	soloud.set3dListenerAt(1, 2, 3);
	soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	soloud.set3dListenerParameters(0, 5, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0);

	soloud.set3dListenerUp(1, 2, 3);
	soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	soloud.set3dListenerParameters(0, 5, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0);

	soloud.set3dListenerVelocity(1, -1, 0);
	soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	soloud.set3dListenerParameters(0, 5, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0);

	int h = soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.set3dSourceAttenuation(h, SoLoud::AudioSource::LINEAR_DISTANCE, 0.5f);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	h = soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.set3dSourceDopplerFactor(h, 2.5f);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	h = soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.set3dSourceMinMaxDistance(h, 1, 20);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	h = soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.set3dSourcePosition(h, 20, 10, 30);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	h = soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.set3dSourceVelocity(h, 2, 1, 3);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	h = soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.set3dSourceParameters(h, 1, 2, 3, 4, 5, 6);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	h = soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.set3dSourceParameters(h, 1, 2, 3, 4, 5, 6);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	soloud.setSpeakerPosition(0, 3, -1, -1);
	soloud.setSpeakerPosition(0, -3, -1, 1);
	soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	soloud.setSpeakerPosition(0, 2, 0, 1);
	soloud.setSpeakerPosition(0, -2, 0, 1);

	wav.set3dListenerRelative(true);
	soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	wav.set3dListenerRelative(false);

	wav.set3dDistanceDelay(true);
	soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000); // skip time to get to when the sound starts 
	soloud.mix(scratch, 1000);
	soloud.mix(scratch, 1000);
	soloud.mix(scratch, 1000);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	wav.set3dDistanceDelay(false);

	wav.set3dDopplerFactor(15.0f);
	soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	wav.set3dDopplerFactor(1.0f);

	wav.set3dAttenuator(&customAC);
	soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	wav.set3dAttenuator(0);

	wav.set3dCollider(&customAC);
	soloud.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	wav.set3dCollider(0);

	wav.setInaudibleBehavior(false, false); // don't tick, but don't kill if inaudible
	h = soloud.play3d(wav, 10, 20, 30, 1, 1, 1, 0.0f);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECK(soloud.isValidVoiceHandle(h) == 1);
	soloud.stopAll();

	h = soloud.play3d(wav, 10, 20, 30, 1, 1, 1, 0.0f);
	soloud.setInaudibleBehavior(h, false, true); // don't tick, kill if inaudible
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECK(soloud.isValidVoiceHandle(h) == 0);
	soloud.stopAll();

	wav.setInaudibleBehavior(false, true); // don't tick, kill if inaudible
	h = soloud.play3d(wav, 10, 20, 30, 1, 1, 1, 0.0f);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECK(soloud.isValidVoiceHandle(h) == 0);
	soloud.stopAll();

	wav.setInaudibleBehavior(false, false); // don't tick, but don't kill if inaudible
	h = soloud.play3d(wav, 10, 20, 30, 1, 1, 1, 0.0f);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	soloud.setVolume(h, 1.0f);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECK_BUF_GTE(ref, scratch, 2000); // fails, looks like 3d audio has some initial volume ramp problem..
	soloud.stopAll();

	wav.setInaudibleBehavior(true, false);
	h = soloud.play3d(wav, 10, 20, 30, 1, 1, 1, 0.0f);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	soloud.setVolume(h, 1.0f);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	CHECK_BUF_NONZERO(scratch, 2000);
	CHECKLASTKNOWN(scratch, 2000);
	soloud.stopAll();

	soloud.play(bus);
	bus.play3d(wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(ref, 1000);
	CHECK_BUF_NONZERO(ref, 2000);
	CHECKLASTKNOWN(ref, 2000);
	soloud.stopAll();

	soloud.play(bus);
	bus.play3dClocked(2.01f, wav, 10, 20, 30, 1, 1, 1);
	soloud.stopAll();
	soloud.play(bus);
	bus.play3dClocked(2.02f, wav, 10, 20, 30, 1, 1, 1);
	soloud.update3dAudio();
	soloud.mix(scratch, 1000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	CHECK_BUF_NONZERO(scratch, 2000);
	CHECKLASTKNOWN(scratch, 2000);
	soloud.stopAll();

	float x, y, z;
	soloud.setSpeakerPosition(0, 1, 2, 3);
	soloud.getSpeakerPosition(0, x, y, z);
	CHECK(x == 1 && y == 2 && z == 3);
	soloud.setSpeakerPosition(0, 4, 5, 6);
	soloud.getSpeakerPosition(0, x, y, z);
	CHECK(x != 1 && y != 2 && z != 3);

	soloud.deinit();
}

// Test various filter options
//
// BiquadResonantFilter.setParams
// LofiFilter.setParams
// EchoFilter.setParams
// BassboostFilter.setParams
// FlangerFilter.setParams
// DCRemovalFilter.setParams
// Soloud.setFilterParameter
// Soloud.fadeFilterParameter
// Soloud.oscillateFilterParameter
// Soloud.setGlobalFilter
// WaveShaperFilter.setParams
void testFilters()
{
	float scratch[2048];
	float ref[2048];
	float ref2[2048];
	SoLoud::result res;
	SoLoud::Soloud soloud;
	SoLoud::Wav wav;
	generateTestWave(wav);
	SoLoud::BiquadResonantFilter biquad;
	SoLoud::LofiFilter lofi;
	SoLoud::EchoFilter echo;
	SoLoud::BassboostFilter bass;
	SoLoud::FlangerFilter flang;
	SoLoud::DCRemovalFilter dc;
	SoLoud::FFTFilter fft;
	SoLoud::RobotizeFilter rob;
	SoLoud::WaveShaperFilter wshap;

	res = soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, SoLoud::Soloud::NULLDRIVER);
	CHECK_RES(res);

	soloud.play(wav);
	soloud.mix(ref, 1000);
	soloud.stopAll();
	CHECKLASTKNOWN(ref, 2000);


	lofi.setParams(4000, 5);
	wav.setFilter(0, &lofi);
	soloud.play(wav);
	soloud.mix(ref2, 1000);
	CHECKLASTKNOWN(ref2, 2000);
	CHECK_BUF_DIFF(ref, ref2, 2000);
	soloud.stopAll();
	lofi.setParams(2000, 3);
	soloud.play(wav);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref2, scratch, 2000);
	soloud.stopAll();
	lofi.setParams(4000, 5);
	int h = soloud.play(wav);
	soloud.setFilterParameter(h, 0, 0, 0.5f);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	lofi.setParams(4000, 5);
	h = soloud.play(wav);
	soloud.fadeFilterParameter(h, 0, 0, 0.5f, 1.0f);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	lofi.setParams(4000, 5);
	h = soloud.play(wav);
	soloud.oscillateFilterParameter(h, 0, 0, 0.25f, 0.75f, 0.5f);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	biquad.setParams(SoLoud::BiquadResonantFilter::LOWPASS, 2000, 5);
	wav.setFilter(0, &biquad);
	soloud.play(wav);
	soloud.mix(ref2, 1000);
	CHECKLASTKNOWN(ref2, 2000);
	CHECK_BUF_DIFF(ref, ref2, 2000);
	soloud.stopAll();
	biquad.setParams(SoLoud::BiquadResonantFilter::HIGHPASS, 1000, 5);
	soloud.play(wav);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref2, scratch, 2000);
	soloud.stopAll();

	echo.setParams(0.05f, 0.5f, 0.5f);
	wav.setFilter(0, &echo);
	soloud.play(wav);
	soloud.mix(ref2, 1000);
	CHECKLASTKNOWN(ref2, 2000);
	CHECK_BUF_DIFF(ref, ref2, 2000);
	soloud.stopAll();
	echo.setParams(0.01f, 0.75f, 0.1f);
	soloud.play(wav);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref2, scratch, 2000);
	soloud.stopAll();

	bass.setParams(2);
	wav.setFilter(0, &bass);
	soloud.play(wav);
	soloud.mix(ref2, 1000);
	CHECKLASTKNOWN(ref2, 2000);
	CHECK_BUF_DIFF(ref, ref2, 2000);
	soloud.stopAll();
	bass.setParams(10);
	soloud.play(wav);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref2, scratch, 2000);
	soloud.stopAll();

	dc.setParams(0.1f);
	wav.setFilter(0, &dc);
	soloud.play(wav);
	soloud.mix(ref2, 1000);
	CHECKLASTKNOWN(ref2, 2000);
	CHECK_BUF_DIFF(ref, ref2, 2000);
	soloud.stopAll();
	dc.setParams(0.5f);
	soloud.play(wav);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref2, scratch, 2000);
	soloud.stopAll();

	flang.setParams(0.05f, 10);
	wav.setFilter(0, &flang);
	soloud.play(wav);
	soloud.mix(ref2, 1000);
	CHECKLASTKNOWN(ref2, 2000);
	CHECK_BUF_DIFF(ref, ref2, 2000);
	soloud.stopAll();
	flang.setParams(0.005f, 5);
	soloud.play(wav);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref2, scratch, 2000);
	soloud.stopAll();
	wav.setFilter(0, 0);
	soloud.setGlobalFilter(0, &flang);
	soloud.play(wav);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref2, scratch, 2000);
	soloud.stopAll();

	wav.setFilter(0, &fft);
	soloud.play(wav);
	soloud.mix(ref2, 1000);
	CHECKLASTKNOWN(ref2, 2000);
	CHECK_BUF_DIFF(ref, ref2, 2000);
	soloud.stopAll();
	wav.setFilter(0, 0);

	wav.setFilter(0, &rob);
	soloud.play(wav);
	soloud.mix(ref2, 1000);
	CHECKLASTKNOWN(ref2, 2000);
	CHECK_BUF_DIFF(ref, ref2, 2000);
	soloud.stopAll();
	wav.setFilter(0, 0);

	wshap.setParams(0.05f);
	wav.setFilter(0, &wshap);
	soloud.play(wav);
	soloud.mix(ref2, 1000);
	CHECKLASTKNOWN(ref2, 2000);
	CHECK_BUF_DIFF(ref, ref2, 2000);
	soloud.stopAll();
	wshap.setParams(0.005f);
	soloud.play(wav);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref2, scratch, 2000);
	soloud.stopAll();
	wav.setFilter(0, 0);

	soloud.deinit();
}

// Test various core functionality
// 
// Soloud.setGlobalVolume
// Soloud.setPostClipScaler
// Soloud.setPause
// Soloud.setPauseAll
// Soloud.setRelativePlaySpeed
// Soloud.setSamplerate
// Soloud.setPan
// Soloud.setPanAbsolute
// Soloud.setVolume
// Wav.setVolume
// Soloud.fadeVolume
// Soloud.fadePan
// Soloud.fadeRelativePlaySpeed
// Soloud.fadeGlobalVolume
// Soloud.schedulePause
// Soloud.scheduleStop
// Soloud.oscillateVolume
// Soloud.oscillatePan
// Soloud.oscillateRelativePlaySpeed
// Soloud.oscillateGlobalVolume
// Soloud.setLooping
// Soloud.getLoopCount
// Soloud.createVoiceGroup
// Soloud.destroyVoiceGroup
// Soloud.addVoiceToGroup
// Soloud.isVoiceGroup
// Soloud.isVoiceGroupEmpty
// Soloud.countAudioSource
// Soloud.getStreamPosition
void testCore()
{
	float scratch[2048];
	float ref[2048];
	SoLoud::result res;
	SoLoud::Soloud soloud;
	SoLoud::Wav wav;
	generateTestWave(wav);
	res = soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, SoLoud::Soloud::NULLDRIVER);
	CHECK_RES(res);

	soloud.setPostClipScaler(1.0f);
	soloud.setGlobalVolume(1.0f);
	soloud.play(wav);
	soloud.mix(ref, 1000);
	soloud.stopAll();

	soloud.setGlobalVolume(0.5f);
	soloud.play(wav);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_GTE(ref, scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	soloud.setGlobalVolume(1.0f);

	soloud.setPostClipScaler(0.5f);
	soloud.play(wav);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_GTE(ref, scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	soloud.setPostClipScaler(1.0f);

	int h = soloud.play(wav);
	soloud.setPause(h, true);
	soloud.mix(scratch, 1000);
	CHECK_BUF_ZERO(scratch, 2000);
	soloud.stopAll();

	soloud.play(wav);
	soloud.setPauseAll(true);
	soloud.mix(scratch, 1000);
	CHECK_BUF_ZERO(scratch, 2000);
	soloud.stopAll();

	h = soloud.play(wav);
	soloud.setRelativePlaySpeed(h, 0.3f);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	h = soloud.play(wav);
	soloud.setSamplerate(h, 12345);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	h = soloud.play(wav);
	soloud.setPan(h, 0.75f);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	h = soloud.play(wav);
	soloud.setPanAbsolute(h, 0.75f, 0.25f);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	wav.setVolume(0.5f);
	h = soloud.play(wav);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_GTE(ref, scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	wav.setVolume(1.0f);

	h = soloud.play(wav);
	soloud.setVolume(h, 0.5f);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_GTE(ref, scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	h = soloud.play(wav);
	soloud.fadeVolume(h, 0.5f, 1.0f);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_GTE(ref, scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	h = soloud.play(wav);
	soloud.fadePan(h, 0.75f, 1.0f);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	h = soloud.play(wav);
	soloud.fadeRelativePlaySpeed(h, 0.5f, 1.0f);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	soloud.play(wav);
	soloud.fadeGlobalVolume(0.5f, 1.0f);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_GTE(ref, scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	soloud.setGlobalVolume(1.0f);

	h = soloud.play(wav);
	soloud.schedulePause(h, 0.015f); // note: pausescheduler works on mix granularity
	soloud.mix(scratch, 500);
	soloud.mix(scratch+1000, 500);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_NONZERO(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	CHECK(soloud.getVoiceCount() > 0);
	soloud.stopAll();

	h = soloud.play(wav);
	soloud.scheduleStop(h, 0.015f); // note: stopscheduler works on mix granularity
	soloud.mix(scratch, 500);
	soloud.mix(scratch + 1000, 500);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_NONZERO(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	CHECK(soloud.getVoiceCount() == 0);
	soloud.stopAll();

	h = soloud.play(wav);
	soloud.oscillateVolume(h, 0.25f, 0.75f, 0.2f);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_GTE(ref, scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	h = soloud.play(wav);
	soloud.oscillatePan(h, 0.25f, 0.75f, 0.2f);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	h = soloud.play(wav);
	soloud.oscillateRelativePlaySpeed(h, 0.75f, 1.25f, 0.2f);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();

	soloud.play(wav);
	soloud.oscillateGlobalVolume(0.25f, 0.75f, 0.2f);
	soloud.mix(scratch, 1000);
	CHECKLASTKNOWN(scratch, 2000);
	CHECK_BUF_GTE(ref, scratch, 2000);
	CHECK_BUF_DIFF(ref, scratch, 2000);
	soloud.stopAll();
	soloud.setGlobalVolume(1.0f);

	h = soloud.play(wav);
	soloud.setLooping(h, false);
	int i;
	for (i = 0; i < 100; i++)
		soloud.mix(scratch, 1000);
	CHECK(soloud.getVoiceCount() == 0);
	soloud.stopAll();

	h = soloud.play(wav);
	soloud.setLooping(h, true);
	CHECK(soloud.getLoopCount(h) == 0);
	for (i = 0; i < 100; i++)
		soloud.mix(scratch, 1000);
	CHECK(soloud.getVoiceCount() != 0);
	CHECK(soloud.getLoopCount(h) != 0);
	soloud.stopAll();

	int vg = soloud.createVoiceGroup();
	CHECK(soloud.isVoiceGroup(vg) != 0);
	CHECK(soloud.isVoiceGroupEmpty(vg) != 0);
	h = soloud.play(wav);
	soloud.addVoiceToGroup(vg, h);
	CHECK(soloud.isVoiceGroup(h) == 0);
	CHECK(soloud.isVoiceGroupEmpty(vg) == 0);
	soloud.destroyVoiceGroup(vg);
	CHECK(soloud.isVoiceGroup(vg) == 0);

	h = soloud.play(wav);
	CHECK(soloud.getStreamPosition(h) == 0);
	soloud.setLooping(h, true);
	for (i = 0; i < 100; i++)
		soloud.mix(scratch, 1000);
	CHECK(soloud.getStreamPosition(h) != 0);
	CHECK(soloud.countAudioSource(wav) != 0);
	soloud.stopAll();
	CHECK(soloud.countAudioSource(wav) == 0);


	soloud.deinit();
}

// Test speech audio source
//
// Speech.setText
// Speech.setParams
// Speech.setLooping
// Speech.setLoopPoint
// Speech.getLoopPoint
// Speech.stop
// Soloud.getLoopPoint
// Soloud.setLoopPoint
void testSpeech()
{
	float scratch[2048];
	float ref[2048];
	SoLoud::result res;
	SoLoud::Soloud soloud;
	SoLoud::Speech speech;
	res = soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, SoLoud::Soloud::NULLDRIVER);
	CHECK_RES(res);

	speech.setParams(1330, 10, 0.5f, 1);
	speech.setText("Why is it so loud");
	soloud.play(speech);
	soloud.mix(ref, 1000);
	CHECK_BUF_NONZERO(ref, 2000);
	CHECKLASTKNOWN(ref, 2000);
	soloud.stopAll();

	speech.setParams(1330, 10, 0.5f, 1);
	speech.setText("Why is it so loud");
	soloud.play(speech);
	soloud.mix(scratch, 1000);
	CHECK_BUF_SAME(scratch, ref, 2000);
	CHECKLASTKNOWN(scratch, 2000);
	soloud.stopAll();

	speech.setText("a different text");
	soloud.play(speech);
	soloud.mix(scratch, 1000);
	CHECK_BUF_DIFF(scratch, ref, 2000);
	CHECKLASTKNOWN(scratch, 2000);
	soloud.stopAll();
	speech.setText("Why is it so loud");

	speech.setParams(1000, 5, 0, 2);
	soloud.play(speech);
	soloud.mix(scratch, 1000);
	CHECK_BUF_DIFF(scratch, ref, 2000);
	CHECKLASTKNOWN(scratch, 2000);
	soloud.stopAll();
	speech.setParams(1330, 10, 0.5f, 1);

	speech.setLooping(false);
	soloud.play(speech);
	int i;
	for (i = 0; i < 100; i++)
		soloud.mix(scratch, 1000);
	CHECK(soloud.getActiveVoiceCount() == 0);
	soloud.stopAll();

	speech.setLooping(true);
	soloud.play(speech);
	for (i = 0; i < 100; i++)
		soloud.mix(scratch, 1000);
	soloud.mix(ref, 1000);
	CHECK(soloud.getActiveVoiceCount() != 0);
	speech.stop();
	CHECK(soloud.getActiveVoiceCount() == 0);
	soloud.stopAll();

	speech.setLoopPoint(0.1f);
	CHECK(speech.getLoopPoint() == 0.1f);
	speech.setLoopPoint(0.5f);
	CHECK(speech.getLoopPoint() != 0.1f);
	int handle = soloud.play(speech);
	soloud.setLoopPoint(handle, 0.1f);
	CHECK(soloud.getLoopPoint(handle) == 0.1f);
	soloud.setLoopPoint(handle, 0.5f);
	CHECK(soloud.getLoopPoint(handle) != 0.1f);

	for (i = 0; i < 100; i++)
		soloud.mix(scratch, 1000);
	soloud.mix(scratch, 1000);
	CHECK_BUF_DIFF(ref, scratch, 1000);
	CHECKLASTKNOWN(ref, 1000);

	soloud.deinit();
}

void testMixer()
{
	SoLoud::Soloud soloud;
	SoLoud::Wav wav;
	soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, SoLoud::Soloud::NULLDRIVER);

	float val[16] = { 0.8f, -0.8f, 0.8f, -0.8f, 0.8f, -0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f };
	wav.loadRawWave(val, 2, 441, 1, true);
	float scratch[2048];
	wav.setLooping(true);
	int h = soloud.play(wav);
	int i;
	for (i = 0; i < 10; i++)
		soloud.mix(scratch + 200 * i, 100);
	int waszero = 0;
	for (i = 0; i < 2000; i++)
		if (scratch[i] < 0.00001)
		{
			if (!waszero)
			{
				printf("Zero at index %d", i);
			}
			waszero = 1;
		}
		else
		{
			if (waszero)
			{
				printf(" - %d\n", i - 1);
			}
			waszero = 0;
		}
	if (waszero)
	{
		printf(" - %d\n", i - 1);
	}

	soloud.stopAll();
	soloud.deinit();
}

// base
// avg 0.459, med 0.467 +- 0.033 (0.450 - 0.483)
// avg 0.462, med 0.477 + -0.063 (0.446 - 0.509)
// avg 0.466, med 0.485 +- 0.056 (0.457 - 0.513)

// resamplers
// avg 0.474, med 0.477 +- 0.037 (0.458 - 0.495)
// avg 0.474, med 0.479 +- 0.029 (0.465 - 0.494)
// avg 0.470, med 0.474 +- 0.033 (0.457 - 0.490)

void testSpeedThings()
{
	float scratch[2048];
	SoLoud::result res;
	SoLoud::Soloud soloud;
	SoLoud::Wav wav;
	res = soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, SoLoud::Soloud::NULLDRIVER);
	CHECK_RES(res);
	int j;
	generateTestWave(wav);
	int k;
	long t = 0, c = 0, mn = 1000000, mx = 0;
	long fst = getmsec();
	for (k = 0; k < 100; k++)
	{
		long st = getmsec();
		for (j = 0; j < 500; j++)
		{
			int i;
			for (i = 0; i < 10; i++)
			{
				soloud.play(wav);
			}
			for (i = 0; i < 20; i++)
				soloud.mix(scratch, 1000);
		}
		long et = getmsec();
		c++;
		long d = et - st;
		t += d;
		if (mn > d) mn = d;
		if (mx < d) mx = d;

		printf("Mix loop took %3.3f sec, avg %3.3f, med %3.3f +- %3.3f (%3.3f - %3.3f)\n", (et - st) / 1000.0f, t / (c * 1000.0f), (mn+mx) / 2000.0f, (mx-mn) / 1000.0f, mn / 1000.0f, mx / 1000.0f);
	}
	long fet = getmsec();
	printf("Total %3.3f sec\n", (fet - fst) / 1000.0f);
	soloud.deinit();
}

int main(int parc, char ** pars)
{
#ifndef NO_LASTKNOWN_CHECK
	lastknownfile = fopen("lastknown.wav", "rb");
	if (!lastknownfile)
	{
		printf("lastknown.wav not found, writing one.\n");
		lastknownfile = fopen("lastknown.wav", "wb");
		lastknownwrite = 1;
	}
	else
	{
		// skip header
		int i;
		for (i = 0; i < 46; i++)
			fgetc(lastknownfile);
	}
	writeHeader();
#endif

	testMisc();
	testGetters();
	testVis();
	testPlay();
	testMixBusPaths();
	test3d();
	testFilters();
	testCore();
	testSpeech();
	testSpeedThings();
//	testMixer();
	printf("\n%d tests, %d error(s) ", tests, errorcount);
	if (!lastknownwrite && errorcount)
		printf("(To rebuild lastknown.wav, simply delete it)\n");
	printf("\n");
#ifndef NO_LASTKNOWN_CHECK
	writeHeader();
	if (lastknownfile)
		fclose(lastknownfile);
	if (lastknownfile && lastknownwrite)
		printf("lastknown.wav written.\n");
#endif
	return 0;
}

/*
TODO:
----
SoLoud::Monotone
SoLoud::Openmpt
SoLoud::Queue
SoLoud::WavStream
SoLoud::Vizsn
SoLoud::Vic
SoLoud::TedSid
Wav.load
Wav.loadMem
Wav.loadFile
Wav.getLength
Wav.loadRawWave8
Wav.loadRawWave16
Wav.loadRawWave
WavStream.load
WavStream.loadMem
WavStream.loadToMem
WavStream.loadFile
WavStream.loadFileToMem
WavStream.getLength
Sfxr.resetParams
Sfxr.loadParams
Sfxr.loadParamsMem
Sfxr.loadParamsFile
Sfxr.loadPreset
Openmpt.load
Openmpt.loadMem
Openmpt.loadFile
Monotone.setParams
Monotone.load
Monotone.loadMem
Monotone.loadFile
TedSid.load
TedSid.loadToMem
TedSid.loadMem
TedSid.loadFileToMem
TedSid.loadFile
Soloud.getInfo
Queue.play
Queue.getQueueCount
Queue.isCurrentlyPlaying
Queue.setParamsFromAudioSource
Queue.setParams
Vic.setModel
Vic.getModel
Vic.setRegister
Vic.getRegister
Vizsn.setText

Not tested - abstract class
---------------------------
AudioAttenuator.attenuate

Not tested - the functionality is the same for all audio sources, tested for some source:
-----------------------------------------------------------------------------------------
Queue.setVolume
Vic.setVolume
Vizsn.setVolume
Wav.setLooping
WavStream.setLooping
Sfxr.setLooping
Openmpt.setLooping
Monotone.setLooping
TedSid.setLooping
Queue.setLooping
Queue.setInaudibleBehavior
Vic.setLooping
Vizsn.setLooping
Bus.setLoopPoint
Bus.getLoopPoint
Monotone.setLoopPoint
Monotone.getLoopPoint
Openmpt.setLoopPoint
Openmpt.getLoopPoint
Queue.setLoopPoint
Queue.getLoopPoint
Sfxr.setLoopPoint
Sfxr.getLoopPoint
TedSid.setLoopPoint
TedSid.getLoopPoint
Vic.setLoopPoint
Vic.getLoopPoint
Vizsn.setLoopPoint
Vizsn.getLoopPoint
Wav.setLoopPoint
Wav.getLoopPoint
WavStream.setLoopPoint
WavStream.getLoopPoint
Wav.stop
WavStream.stop
Sfxr.stop
Openmpt.stop
Monotone.stop
TedSid.stop
Bus.setLooping
Bus.stop
TedSid.setVolume
Monotone.setVolume
Openmpt.setVolume
Sfxr.setVolume
WavStream.setVolume
Speech.setVolume
Bus.setVolume
Bus.setFilter
Bus.set3dMinMaxDistance
Bus.set3dAttenuation
Bus.set3dDopplerFactor
Bus.set3dListenerRelative
Bus.set3dDistanceDelay
Bus.set3dCollider
Bus.set3dAttenuator
Bus.setInaudibleBehavior
Speech.set3dMinMaxDistance
Speech.set3dAttenuation
Speech.set3dDopplerFactor
Speech.set3dListenerRelative
Speech.set3dDistanceDelay
Speech.set3dCollider
Speech.set3dAttenuator
Speech.setInaudibleBehavior
Speech.setFilter
WavStream.set3dMinMaxDistance
WavStream.set3dAttenuation
WavStream.set3dDopplerFactor
WavStream.set3dListenerRelative
WavStream.set3dDistanceDelay
WavStream.set3dCollider
WavStream.set3dAttenuator
WavStream.setInaudibleBehavior
WavStream.setFilter
Sfxr.set3dMinMaxDistance
Sfxr.set3dAttenuation
Sfxr.set3dDopplerFactor
Sfxr.set3dListenerRelative
Sfxr.set3dDistanceDelay
Sfxr.set3dCollider
Sfxr.set3dAttenuator
Sfxr.setInaudibleBehavior
Sfxr.setFilter
Openmpt.set3dMinMaxDistance
Openmpt.set3dAttenuation
Openmpt.set3dDopplerFactor
Openmpt.set3dListenerRelative
Openmpt.set3dDistanceDelay
Openmpt.set3dCollider
Openmpt.set3dAttenuator
Openmpt.setInaudibleBehavior
Openmpt.setFilter
Monotone.set3dMinMaxDistance
Monotone.set3dAttenuation
Monotone.set3dDopplerFactor
Monotone.set3dListenerRelative
Monotone.set3dDistanceDelay
Monotone.set3dCollider
Monotone.set3dAttenuator
Monotone.setInaudibleBehavior
Monotone.setFilter
TedSid.set3dMinMaxDistance
TedSid.set3dAttenuation
TedSid.set3dDopplerFactor
TedSid.set3dListenerRelative
TedSid.set3dDistanceDelay
TedSid.set3dCollider
TedSid.set3dAttenuator
TedSid.setInaudibleBehavior
TedSid.setFilter
Vizsn.set3dMinMaxDistance
Vizsn.set3dAttenuation
Vizsn.set3dDopplerFactor
Vizsn.set3dListenerRelative
Vizsn.set3dDistanceDelay
Vizsn.set3dCollider
Vizsn.set3dAttenuator
Vizsn.setInaudibleBehavior
Vizsn.setFilter
Vic.set3dMinMaxDistance
Vic.set3dAttenuation
Vic.set3dDopplerFactor
Vic.set3dListenerRelative
Vic.set3dDistanceDelay
Vic.set3dCollider
Vic.set3dAttenuator
Vic.setInaudibleBehavior
Vic.setFilter
Queue.set3dMinMaxDistance
Queue.set3dAttenuation
Queue.set3dDopplerFactor
Queue.set3dListenerRelative
Queue.set3dDistanceDelay
Queue.set3dCollider
Queue.set3dAttenuator
Queue.setFilter
Vizsn.stop
Queue.stop
Vic.stop
*/