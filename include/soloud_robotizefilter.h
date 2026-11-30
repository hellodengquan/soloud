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

#ifndef SOLOUD_ROBOTIZEFILTER_H
#define SOLOUD_ROBOTIZEFILTER_H

#include "soloud.h"
#include "soloud_filter.h"
#include "soloud_misc.h"

namespace SoLoud
{
	class RobotizeFilter;

	class RobotizeFilterInstance : public FilterInstance
	{
		enum FILTERATTRIBUTE
		{
			WET = 0,
			FREQ,
			WAVE,
			SYNC
		};
		RobotizeFilter *mParent;
		// Continuous carrier phase (0..1) of each channel while phase locking
		// to the playback clock is enabled.
		double mPhase[MAX_CHANNELS];
		// Playback clock time each channel's phase was last anchored to.
		time mLastAnchorTime[MAX_CHANNELS];
	public:
		virtual void filterChannel(float *aBuffer, unsigned int aSamples, float aSamplerate, time aTime, unsigned int aChannel, unsigned int aChannels);
		RobotizeFilterInstance(RobotizeFilter *aParent);
	};

	class RobotizeFilter : public Filter
	{
	public:
		enum FILTERATTRIBUTE
		{
			WET = 0,
			FREQ,
			WAVE,
			SYNC
		};
		float mFreq;
		int mWave;
		// When true, the modulation carrier is derived from the global playback
		// clock instead of the source stream, so every instance shares the same
		// phase and the modulation period is independent of the source sample
		// rate and of the source block boundaries.
		bool mSync;
		virtual int getParamCount();
		virtual const char* getParamName(unsigned int aParamIndex);
		virtual unsigned int getParamType(unsigned int aParamIndex);
		virtual float getParamMax(unsigned int aParamIndex);
		virtual float getParamMin(unsigned int aParamIndex);
		void setParams(float aFreq, int aWaveform, bool aSync = false);
		virtual FilterInstance *createInstance();
		RobotizeFilter();
	};
}

#endif