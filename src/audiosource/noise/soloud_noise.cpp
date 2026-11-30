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

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "soloud_noise.h"

namespace SoLoud
{
	NoiseState::NoiseState()
	{
		// Match the default timbre of a Noise source: white noise.
		mOctaveScale[0] = 1.0f;
		for (int i = 1; i < 10; i++)
			mOctaveScale[i] = 0.0f;
		setSeed(0xfade);
	}

	void NoiseState::setSeed(unsigned int aSeed)
	{
		mSeed = aSeed;
		mPrg.srand((int)aSeed);
		// Restart the band update cycles from the same phase a fresh
		// instance starts with.
		for (int i = 0; i < 10; i++)
		{
			mBandStep[i] = 1 << i;
			mBandValue[i] = 0;
		}
	}

	void NoiseState::setOctaveScale(float aOct0, float aOct1, float aOct2, float aOct3, float aOct4, float aOct5, float aOct6, float aOct7, float aOct8, float aOct9)
	{
		mOctaveScale[0] = aOct0;
		mOctaveScale[1] = aOct1;
		mOctaveScale[2] = aOct2;
		mOctaveScale[3] = aOct3;
		mOctaveScale[4] = aOct4;
		mOctaveScale[5] = aOct5;
		mOctaveScale[6] = aOct6;
		mOctaveScale[7] = aOct7;
		mOctaveScale[8] = aOct8;
		mOctaveScale[9] = aOct9;
	}

	NoiseInstance::NoiseInstance(Noise *aParent)
	{
		for (int i = 0; i < 10; i++)
			mOctaveScale[i] = aParent->mOctaveScale[i];
		mSeed = aParent->mSeed;
		mPrg.srand((int)mSeed);
		for (int i = 0; i < 10; i++)
		{
			mOctaveStep[i] = 1 << i;
			mOctaveValue[i] = 0;
		}
		mStateful = false;
	}

	NoiseInstance::NoiseInstance(Noise * /*aParent*/, const NoiseState &aState)
	{
		// A continuation instance keeps the band update cycles running
		// across getAudio() calls instead of restarting them per call.
		mStateful = false;
		setState(aState);
	}

	NoiseInstance::~NoiseInstance()
	{

	}

	void NoiseInstance::setState(const NoiseState &aState)
	{
		mSeed = aState.mSeed;
		mPrg = aState.mPrg;
		for (int i = 0; i < 10; i++)
		{
			mOctaveScale[i] = aState.mOctaveScale[i];
			mOctaveStep[i] = aState.mBandStep[i];
			mOctaveValue[i] = aState.mBandValue[i];
		}
		mStateful = true;
	}

	void NoiseInstance::getState(NoiseState &aState)
	{
		aState.mSeed = mSeed;
		aState.mPrg = mPrg;
		for (int i = 0; i < 10; i++)
		{
			aState.mOctaveScale[i] = mOctaveScale[i];
			aState.mBandStep[i] = mOctaveStep[i];
			aState.mBandValue[i] = mOctaveValue[i];
		}
	}

	void NoiseInstance::setOctaveScale(float aOct0, float aOct1, float aOct2, float aOct3, float aOct4, float aOct5, float aOct6, float aOct7, float aOct8, float aOct9)
	{
		// Only the weights change; the random sequence and band update
		// cycles are left untouched.
		mOctaveScale[0] = aOct0;
		mOctaveScale[1] = aOct1;
		mOctaveScale[2] = aOct2;
		mOctaveScale[3] = aOct3;
		mOctaveScale[4] = aOct4;
		mOctaveScale[5] = aOct5;
		mOctaveScale[6] = aOct6;
		mOctaveScale[7] = aOct7;
		mOctaveScale[8] = aOct8;
		mOctaveScale[9] = aOct9;
	}

	unsigned int NoiseInstance::getAudio(float* aBuffer, unsigned int aSamplesToRead, unsigned int /*aBufferSize*/)
	{
		float totalscale = 0;
		for (int j = 0; j < 10; j++)
		{
			if (!mStateful)
			{
				// Original behavior: each block restarts the band update
				// cycles. This keeps calls that do not use continuation
				// sounding exactly like before.
				mOctaveValue[j] = 0;
				mOctaveStep[j] = 1 << j;
			}
			totalscale += mOctaveScale[j];
		}

		for (unsigned int i = 0; i < aSamplesToRead; i++)
		{
			aBuffer[i] = mPrg.rand_float() - 0.5f;
			for (int j = 0; j < 10; j++)
			{
				mOctaveStep[j]++;
				if (mOctaveStep[j] > (1 << (j + 1)))
				{
					mOctaveStep[j] = 0;
					mOctaveValue[j] = mPrg.rand_float() - 0.5f;
				}
				aBuffer[i] += mOctaveValue[j] * mOctaveScale[j];
			}
			aBuffer[i] *= 1.0f/totalscale;
		}

		return aSamplesToRead;
	}

	bool NoiseInstance::hasEnded()
	{
		return false;
	}

	void Noise::setOctaveScale(float aOct0, float aOct1, float aOct2, float aOct3, float aOct4, float aOct5, float aOct6, float aOct7, float aOct8, float aOct9)
	{
		mOctaveScale[0] = aOct0;
		mOctaveScale[1] = aOct1;
		mOctaveScale[2] = aOct2;
		mOctaveScale[3] = aOct3;
		mOctaveScale[4] = aOct4;
		mOctaveScale[5] = aOct5;
		mOctaveScale[6] = aOct6;
		mOctaveScale[7] = aOct7;
		mOctaveScale[8] = aOct8;
		mOctaveScale[9] = aOct9;
	}

	void Noise::setType(int aType)
	{
		switch (aType)
		{
		default:
		case WHITE:
			setOctaveScale(1, 0, 0, 0, 0, 0, 0, 0, 0, 0);
			break;
		case PINK:
			setOctaveScale(1, 1, 1, 1, 1, 1, 1, 1, 1, 1);
			break;
		case BROWNISH:
			setOctaveScale(1, 2, 3, 4, 5, 6, 7, 8, 9, 10);
			break;
		case BLUEISH:
			setOctaveScale(10, 9, 8, 7, 6, 5, 4, 3, 2, 1);
			break;
		}
	}

	void Noise::setSeed(unsigned int aSeed)
	{
		mSeed = aSeed;
	}

	void Noise::setState(const NoiseState &aState)
	{
		mState = aState;
		mStateSet = true;
	}

	void Noise::clearState()
	{
		mStateSet = false;
	}

	Noise::Noise()
	{
		mBaseSamplerate = 44100;
		mSeed = 0xfade;
		mStateSet = false;
		setType(WHITE);
	}

	Noise::~Noise()
	{
		stop();
	}


	AudioSourceInstance * Noise::createInstance()
	{
		if (mStateSet)
			return new NoiseInstance(this, mState);
		return new NoiseInstance(this);
	}

	AudioSourceInstance * Noise::createInstance(const NoiseState &aState)
	{
		return new NoiseInstance(this, aState);
	}

	result Noise::getState(handle aVoiceHandle, NoiseState &aState)
	{
		if (!mSoloud)
			return INVALID_PARAMETER;
		result res = INVALID_PARAMETER;
		mSoloud->lockAudioMutex_internal();
		int ch = mSoloud->getVoiceFromHandle_internal(aVoiceHandle);
		if (ch != -1 &&
			mSoloud->mVoice[ch] &&
			mSoloud->mVoice[ch]->mAudioSourceID == mAudioSourceID)
		{
			((NoiseInstance *)mSoloud->mVoice[ch])->getState(aState);
			res = SO_NO_ERROR;
		}
		mSoloud->unlockAudioMutex_internal();
		return res;
	}

	result Noise::setVoiceState(handle aVoiceHandle, const NoiseState &aState)
	{
		if (!mSoloud)
			return INVALID_PARAMETER;
		result res = INVALID_PARAMETER;
		mSoloud->lockAudioMutex_internal();
		int ch = mSoloud->getVoiceFromHandle_internal(aVoiceHandle);
		if (ch != -1 &&
			mSoloud->mVoice[ch] &&
			mSoloud->mVoice[ch]->mAudioSourceID == mAudioSourceID)
		{
			((NoiseInstance *)mSoloud->mVoice[ch])->setState(aState);
			res = SO_NO_ERROR;
		}
		mSoloud->unlockAudioMutex_internal();
		return res;
	}

	result Noise::setVoiceOctaveScale(handle aVoiceHandle, float aOct0, float aOct1, float aOct2, float aOct3, float aOct4, float aOct5, float aOct6, float aOct7, float aOct8, float aOct9)
	{
		if (!mSoloud)
			return INVALID_PARAMETER;
		result res = INVALID_PARAMETER;
		mSoloud->lockAudioMutex_internal();
		int ch = mSoloud->getVoiceFromHandle_internal(aVoiceHandle);
		if (ch != -1 &&
			mSoloud->mVoice[ch] &&
			mSoloud->mVoice[ch]->mAudioSourceID == mAudioSourceID)
		{
			((NoiseInstance *)mSoloud->mVoice[ch])->setOctaveScale(aOct0, aOct1, aOct2, aOct3, aOct4, aOct5, aOct6, aOct7, aOct8, aOct9);
			res = SO_NO_ERROR;
		}
		mSoloud->unlockAudioMutex_internal();
		return res;
	}

};