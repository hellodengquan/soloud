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

#include <string.h>
#include "soloud.h"
#include "soloud_echofilter.h"

// The delay read head is moved with a crossfade instead of a jump. The
// crossfade is as long as the jump itself, but kept between one and twenty
// milliseconds: shorter would click on big changes, longer would let the
// old and new echo positions ring together as a comb filter.
#define ECHO_TRANSITION_MIN_TIME 0.001f
#define ECHO_TRANSITION_MAX_TIME 0.020f

// Bounds for the live delay parameter. The upper bound also keeps a runaway
// fader from allocating an arbitrarily long delay line.
#define ECHO_MIN_DELAY 0.001f
#define ECHO_MAX_DELAY 10.0f

namespace SoLoud
{
	EchoFilterInstance::EchoFilterInstance(EchoFilter *aParent)
	{
		mBuffer = 0;
		mBufferMaxLength = 0;
		mBufferChannels = 0;
		mOffset = 0;
		mBufferLength = 0;
		mOldLength = 0;
		mTransitionLength = 0;
		mTransitionPos = 0;
		initParams(4);
		mParam[EchoFilter::DELAY] = aParent->mDelay;
		mParam[EchoFilter::DECAY] = aParent->mDecay;
		mParam[EchoFilter::FILTER] = aParent->mFilter;
	}

	int EchoFilterInstance::delaySamples(float aDelay, float aSamplerate) const
	{
		// Live parameter access does not validate, so clamp the value the same
		// way the effect does; this also keeps the line from growing forever.
		if (aDelay < ECHO_MIN_DELAY)
			aDelay = ECHO_MIN_DELAY;
		if (aDelay > ECHO_MAX_DELAY)
			aDelay = ECHO_MAX_DELAY;
		int len = (int)ceil(aDelay * aSamplerate);
		if (len < 1)
			len = 1;
		return len;
	}

	void EchoFilterInstance::growBuffer(int aMinLength, unsigned int aChannels)
	{
		int newLength = mBufferMaxLength * 2;
		if (newLength < aMinLength)
			newLength = aMinLength;
		if (newLength < 1)
			newLength = 1;

		float *newBuffer = new float[newLength * aChannels];
		if (newBuffer == 0)
			return;

		// Copy history age-wise so that a sample's age in the line does not
		// change: after the copy the write head is at index 0, the sample
		// written one step ago is at newLength-1, twice as long ago twice as
		// far, and so on. This is what keeps the tail of the feedback loop
		// valid across the change.
		int a, j;
		for (j = 0; j < (int)aChannels; j++)
		{
			int oldofs = j * mBufferMaxLength;
			int newofs = j * newLength;
			newBuffer[newofs] = 0;
			for (a = 1; a < newLength; a++)
			{
				int oldindex = mOffset - a;
				if (oldindex < 0)
					oldindex += mBufferMaxLength;
				newBuffer[newofs + newLength - a] = (a <= mBufferMaxLength) ? mBuffer[oldofs + oldindex] : 0;
			}
		}

		delete[] mBuffer;
		mBuffer = newBuffer;
		mBufferMaxLength = newLength;
		mOffset = 0;
	}

	void EchoFilterInstance::filter(float *aBuffer, unsigned int aSamples, unsigned int aBufferSize, unsigned int aChannels, float aSamplerate, double aTime)
	{
		updateParams(aTime);

		int requested = delaySamples(mParam[EchoFilter::DELAY], aSamplerate);

		if (mBuffer == 0 || mBufferChannels != (int)aChannels)
		{
			// We only know channels and sample rate at this point.. not really optimal
			delete[] mBuffer;
			mBufferMaxLength = requested;
			mBufferChannels = (int)aChannels;
			mBuffer = new float[mBufferMaxLength * aChannels];
			memset(mBuffer, 0, sizeof(float) * mBufferMaxLength * aChannels);
			mOffset = 0;
			mBufferLength = requested;
			mOldLength = requested;
			mTransitionLength = 0;
			mTransitionPos = 0;
		}
		else
		{
			// Grow, never shrink: the delay line has to outlive the old delay
			// so its feedback tail is still there for the transition and for
			// any later delay change.
			if (requested > mBufferMaxLength)
				growBuffer(requested, aChannels);
			if (requested > mBufferMaxLength)
				requested = mBufferMaxLength;

			if (requested != mBufferLength)
			{
				// The old read head has to continue from where the current
				// blend actually is, so rapid successive changes keep the
				// already-faded position instead of snapping back.
				int oldLength = mBufferLength;
				if (mTransitionLength > 0)
				{
					float g = mTransitionPos / (float)mTransitionLength;
					oldLength = (int)floor(mOldLength + (mBufferLength - mOldLength) * g + 0.5f);
					if (oldLength < 1)
						oldLength = 1;
					if (oldLength > mBufferMaxLength)
						oldLength = mBufferMaxLength;
				}

				mOldLength = oldLength;
				mBufferLength = requested;
				if (mBufferLength == mOldLength)
				{
					mTransitionLength = 0;
					mTransitionPos = 0;
				}
				else
				{
					int jump = mBufferLength - mOldLength;
					if (jump < 0)
						jump = -jump;
					int minTransition = (int)ceil(ECHO_TRANSITION_MIN_TIME * aSamplerate);
					int maxTransition = (int)ceil(ECHO_TRANSITION_MAX_TIME * aSamplerate);
					mTransitionLength = jump;
					if (mTransitionLength < minTransition)
						mTransitionLength = minTransition;
					if (mTransitionLength > maxTransition)
						mTransitionLength = maxTransition;
					if (mTransitionLength < 1)
						mTransitionLength = 1;
					mTransitionPos = 0;
				}
			}
		}

		const float filter = mParam[EchoFilter::FILTER];
		const float decay = mParam[EchoFilter::DECAY];
		const float wet = mParam[EchoFilter::WET];

		unsigned int i, j;
		for (i = 0; i < aSamples; i++)
		{
			int prevofs = mOffset - 1;
			if (prevofs < 0)
				prevofs += mBufferMaxLength;
			int newofs = mOffset - mBufferLength;
			if (newofs < 0)
				newofs += mBufferMaxLength;

			bool transitioning = mTransitionLength > 0;
			int oldofs = 0;
			float g = 1.0f;
			if (transitioning)
			{
				oldofs = mOffset - mOldLength;
				if (oldofs < 0)
					oldofs += mBufferMaxLength;
				g = (mTransitionPos + 1) / (float)mTransitionLength;
				if (g > 1.0f)
					g = 1.0f;
			}

			for (j = 0; j < aChannels; j++)
			{
				int chofs = j * mBufferMaxLength;
				int bchofs = j * aBufferSize;

				float delayed = mBuffer[chofs + newofs];
				if (transitioning)
				{
					delayed = mBuffer[chofs + oldofs] + (delayed - mBuffer[chofs + oldofs]) * g;
				}

				mBuffer[chofs + mOffset] = filter * mBuffer[chofs + prevofs] + (1 - filter) * delayed;

				float n = aBuffer[i + bchofs] + mBuffer[chofs + mOffset] * decay;
				mBuffer[chofs + mOffset] = n;

				aBuffer[i + bchofs] += (n - aBuffer[i + bchofs]) * wet;
			}

			mOffset++;
			if (mOffset >= mBufferMaxLength)
				mOffset = 0;

			if (transitioning)
			{
				mTransitionPos++;
				if (mTransitionPos >= mTransitionLength)
				{
					mTransitionLength = 0;
					mTransitionPos = 0;
					mOldLength = mBufferLength;
				}
			}
		}
	}

	EchoFilterInstance::~EchoFilterInstance()
	{
		delete[] mBuffer;
	}

	EchoFilter::EchoFilter()
	{
		mDelay = 0.3f;
		mDecay = 0.7f;
		mFilter = 0.0f;
	}

	result EchoFilter::setParams(float aDelay, float aDecay, float aFilter)
	{
		if (aDelay <= 0 || aDecay <= 0 || aFilter < 0 || aFilter >= 1.0f)
			return INVALID_PARAMETER;

		mDecay = aDecay;
		mDelay = aDelay;
		mFilter = aFilter;
		
		return 0;
	}

	int EchoFilter::getParamCount()
	{
		return 4;
	}

	const char* EchoFilter::getParamName(unsigned int aParamIndex)
	{
		if (aParamIndex > 3)
			return 0;
		const char *names[4] = {
			"Wet",
			"Delay",
			"Decay",
			"Filter"
		};
		return names[aParamIndex];
	}

	unsigned int EchoFilter::getParamType(unsigned int aParamIndex)
	{
		return FLOAT_PARAM;
	}

	float EchoFilter::getParamMax(unsigned int aParamIndex)
	{
		switch (aParamIndex)
		{
		case DELAY: return ECHO_MAX_DELAY;
		}
		return 1;
	}

	float EchoFilter::getParamMin(unsigned int aParamIndex)
	{
		switch (aParamIndex)
		{
		case DELAY: return ECHO_MIN_DELAY;
		case DECAY: return 0.001f;
		}
		return 0;
	}

	FilterInstance *EchoFilter::createInstance()
	{
		return new EchoFilterInstance(this);
	}
}
