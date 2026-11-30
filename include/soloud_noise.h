/*
SoLoud audio engine
Copyright (c) 2020 Jari Komppa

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

#ifndef SOLOUD_NOISE_H
#define SOLOUD_NOISE_H

#include "soloud.h"
#include "soloud_misc.h"

namespace SoLoud
{
	class Noise;

	// Snapshot of the synthesis state of one noise play instance.
	//
	// The noise generator combines a pseudo-random sequence with ten octave
	// bands, each of which holds a random value for several samples. Storing
	// just the random generator position is not enough to continue exactly
	// from the middle of a band update cycle, so this state also stores the
	// per-band update counters and the values they currently hold.
	//
	// The state is plain data and is copied into each play instance, which
	// means instances restored from the same state are fully independent of
	// each other: generating samples or changing octave weights on one does
	// not advance the random sequence of another.
	class NoiseState
	{
	public:
		NoiseState();

		// Set the random seed and restart the band update cycles. The octave
		// weights are not changed.
		void setSeed(unsigned int aSeed);
		// Set the weight of each octave band. Changing the weights does not
		// advance the random sequence.
		void setOctaveScale(float aOct0, float aOct1, float aOct2, float aOct3, float aOct4, float aOct5, float aOct6, float aOct7, float aOct8, float aOct9);

	public:
		// Random seed the generator was started with.
		unsigned int mSeed;
		// Random generator state.
		Misc::Prg mPrg;
		// Per-band update cycles. The first band gets a new value for every
		// sample, the second for every second sample, and so on.
		int mBandStep[10];
		float mBandValue[10];
		// Octave band weights.
		float mOctaveScale[10];
	};

	class NoiseInstance : public AudioSourceInstance
	{
	public:
		NoiseInstance(Noise *aParent);
		NoiseInstance(Noise *aParent, const NoiseState &aState);
		~NoiseInstance();

		virtual unsigned int getAudio(float *aBuffer, unsigned int aSamplesToRead, unsigned int aBufferSize);
		virtual bool hasEnded();

		// Capture the current synthesis state so playback can continue from
		// this exact sample later.
		void getState(NoiseState &aState);
		// Continue from the given synthesis state. After this the band update
		// cycles run continuously across getAudio() calls, so the produced PCM
		// no longer depends on how the output is split into blocks.
		void setState(const NoiseState &aState);
		// Set the octave band weights of this instance. The random sequence
		// is not touched, so restored instances can be tuned independently.
		void setOctaveScale(float aOct0, float aOct1, float aOct2, float aOct3, float aOct4, float aOct5, float aOct6, float aOct7, float aOct8, float aOct9);

	public:
		unsigned int mSeed;
		float mOctaveScale[10];
		int mOctaveStep[10];
		float mOctaveValue[10];
		Misc::Prg mPrg;
		// When true, band update cycles are kept running across getAudio()
		// calls instead of being restarted for every block.
		bool mStateful;
	};

	class Noise : public AudioSource
	{
	public:

		enum NOISETYPES
		{
			WHITE = 0,
			PINK,
			BROWNISH,
			BLUEISH
		};

		Noise();

		void setOctaveScale(float aOct0, float aOct1, float aOct2, float aOct3, float aOct4, float aOct5, float aOct6, float aOct7, float aOct8, float aOct9);
		void setType(int aType);
		// Set the random seed used by instances created without a stored
		// synthesis state. The default seed is 0xfade.
		void setSeed(unsigned int aSeed);
		// Store a synthesis state that instances created from this source
		// will continue from. Use NoiseState::setSeed() and
		// NoiseState::setOctaveScale() to define a new starting point, or
		// Noise::getState() to capture the state of a playing instance.
		void setState(const NoiseState &aState);
		// Forget a stored synthesis state, returning the source to its default
		// behavior where new instances start from the seed and octave weights
		// set on this source.
		void clearState();
		// Capture the synthesis state of the instance playing with the given
		// voice handle, so it can be restored later with setState() or
		// createInstance(). Returns INVALID_PARAMETER if the handle does not
		// belong to this source.
		result getState(handle aVoiceHandle, NoiseState &aState);
		// Continue the instance playing with the given voice handle from the
		// given synthesis state. Only affects that instance; other instances
		// keep their own random sequence.
		result setVoiceState(handle aVoiceHandle, const NoiseState &aState);
		// Set the octave band weights of the instance playing with the given
		// voice handle. The random sequence is not advanced, so other
		// instances are not affected.
		result setVoiceOctaveScale(handle aVoiceHandle, float aOct0, float aOct1, float aOct2, float aOct3, float aOct4, float aOct5, float aOct6, float aOct7, float aOct8, float aOct9);

		virtual ~Noise();

	public:
		virtual AudioSourceInstance *createInstance();
		// Create an instance that continues from the given synthesis state.
		// The instance is independent of the state (and of other instances
		// created from the same state).
		AudioSourceInstance *createInstance(const NoiseState &aState);
		float mOctaveScale[10];
		// Seed used for instances created without a stored state.
		unsigned int mSeed;
		// Stored synthesis state, used if mStateSet is true.
		NoiseState mState;
		bool mStateSet;
	};
};

#endif
