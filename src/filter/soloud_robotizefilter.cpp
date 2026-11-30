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

#include <string.h>
#include "soloud.h"
#include "soloud_misc.h"
#include "soloud_robotizefilter.h"

namespace SoLoud
{
	RobotizeFilterInstance::RobotizeFilterInstance(RobotizeFilter *aParent)
	{
		unsigned int i;
		mParent = aParent;
		initParams(4);
		mParam[FREQ] = aParent->mFreq;
		mParam[WAVE] = (float)aParent->mWave;
		mParam[SYNC] = aParent->mSync ? 1.0f : 0.0f;
		for (i = 0; i < MAX_CHANNELS; i++)
		{
			mPhase[i] = 0;
			mLastAnchorTime[i] = -1;
		}
	}

	void RobotizeFilterInstance::filterChannel(float *aBuffer, unsigned int aSamples, float aSamplerate, time aTime, unsigned int aChannel, unsigned int aChannels)
	{
		unsigned int i;

		// Parameters are shared by the channels; resolve any live fades once
		// per block so the Sync switch can be toggled while playing.
		if (aChannel == 0)
			updateParams(aTime);

		if (mParam[SYNC] < 0.5f)
		{
			// Legacy behavior: carrier tied to the source stream and restarted
			// per source block, derived from the source stream time modulo an
			// integer sample period.
			if (mParam[FREQ] <= 0)
				return;
			int period = (int)(aSamplerate / mParam[FREQ]);
			if (period < 1)
				period = 1;
			int start = (int)(aTime * aSamplerate) % period;
			for (i = 0; i < aSamples; i++)
			{
				float s = aBuffer[i];
				float wpos = ((start + i) % period) / (float)period;
				s *= SoLoud::Misc::generateWaveform((int)mParam[WAVE], wpos) + 0.5f;
				aBuffer[i] += (s - aBuffer[i]) * mParam[WET];
			}
			return;
		}

		// Playback clock locked. The carrier position is derived from the engine
		// stream time, so every instance - including one whose voice starts late
		// - sits on exactly the same carrier position at the same clock time,
		// and both channels of a voice use that same position. Between clock
		// ticks the phase advances by exactly one full period every 1/frequency
		// seconds (frequency / aSamplerate per sample), so the modulation period
		// is set by the frequency alone and is not changed by the source sample
		// rate or by how the source happens to be split into blocks.
		if (aChannel >= MAX_CHANNELS)
			return;
		if (mParam[FREQ] <= 0 || aSamplerate <= 0)
			return;

		// The engine passes the same clock time for every source block pulled
		// within one output buffer, and advances it between output buffers.
		// Re-anchoring whenever the clock ticks keeps late voices aligned with
		// ones already playing; within a buffer the phase stays continuous.
		if (mLastAnchorTime[aChannel] < 0 || aTime != mLastAnchorTime[aChannel])
		{
			double p = fmod(aTime * (double)mParam[FREQ], 1.0);
			mPhase[aChannel] = (p < 0) ? p + 1.0 : p;
		}
		mLastAnchorTime[aChannel] = aTime;

		double phase = mPhase[aChannel];
		double inc = (double)mParam[FREQ] / (double)aSamplerate;
		for (i = 0; i < aSamples; i++)
		{
			float s = aBuffer[i];
			float wpos = (float)phase;
			s *= SoLoud::Misc::generateWaveform((int)mParam[WAVE], wpos) + 0.5f;
			aBuffer[i] += (s - aBuffer[i]) * mParam[WET];
			phase += inc;
			if (phase >= 1.0)
				phase -= 1.0;
		}
		mPhase[aChannel] = phase;
	}

	RobotizeFilter::RobotizeFilter()
	{
		mFreq = 30;
		mWave = 0;
		mSync = false;
	}

	void RobotizeFilter::setParams(float aFreq, int aWaveform, bool aSync)
	{
		mFreq = aFreq;
		mWave = aWaveform;
		mSync = aSync;
	}

	int RobotizeFilter::getParamCount()
	{
		return 4;
	}

	const char* RobotizeFilter::getParamName(unsigned int aParamIndex)
	{
		if (aParamIndex > 3)
			return 0;
		const char* names[4] = {
			"Wet",
			"Frequency",
			"Waveform",
			"Sync"
		};
		return names[aParamIndex];
	}

	unsigned int RobotizeFilter::getParamType(unsigned int aParamIndex)
	{
		if (aParamIndex == WAVE)
			return INT_PARAM;
		if (aParamIndex == SYNC)
			return BOOL_PARAM;
		return FLOAT_PARAM;
	}

	float RobotizeFilter::getParamMax(unsigned int aParamIndex)
	{
		if (aParamIndex == WAVE)
			return 6;
		if (aParamIndex == FREQ)
			return 100;
		return 1;
	}

	float RobotizeFilter::getParamMin(unsigned int aParamIndex)
	{
		if (aParamIndex == FREQ)
			return 0.1f;
		return 0;
	}

	FilterInstance *RobotizeFilter::createInstance()
	{
		return new RobotizeFilterInstance(this);
	}
}
