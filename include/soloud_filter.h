/*
SoLoud audio engine
Copyright (c) 2013-2014 Jari Komppa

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

#ifndef SOLOUD_FILTER_H
#define SOLOUD_FILTER_H

#include "soloud.h"

namespace SoLoud
{
	class Fader;

	// One recorded point on a filter parameter's time trajectory.
	// The time is the engine stream time at which the parameter value was used.
	struct FilterParameterPoint
	{
		time mTime;
		float mValue;
	};

	// Per-parameter history of the filter's automated parameter values.
	// Every filter instance owns its own history, so instances mixing the same
	// audio source (dry voices, busses, global filters) never share trajectories.
	struct FilterParameterHistory
	{
		FilterParameterPoint *mPoints;
		unsigned int mCount;
		unsigned int mCapacity;
		FilterParameterHistory();
		~FilterParameterHistory();
	};

	class FilterInstance
	{
	public:
		unsigned int mNumParams;
		unsigned int mParamChanged;
		float *mParam;
		Fader *mParamFader;
		// Recorded automation trajectories, one per filter parameter.
		// Allocated in initParams; points grow lazily while recording.
		FilterParameterHistory *mParamHistory;
		// Nonzero while the engine is recording parameter trajectories.
		int mHistoryRecording;


		FilterInstance();
		virtual result initParams(int aNumParams);
		virtual void updateParams(time aTime);
		virtual void filter(float *aBuffer, unsigned int aSamples, unsigned int aBufferSize, unsigned int aChannels, float aSamplerate, time aTime);
		virtual void filterChannel(float *aBuffer, unsigned int aSamples, float aSamplerate, time aTime, unsigned int aChannel, unsigned int aChannels);
		virtual float getFilterParameter(unsigned int aAttributeId);
		virtual void setFilterParameter(unsigned int aAttributeId, float aValue);
		virtual void fadeFilterParameter(unsigned int aAttributeId, float aTo, time aTime, time aStartTime);
		virtual void oscillateFilterParameter(unsigned int aAttributeId, float aFrom, float aTo, time aTime, time aStartTime);

		// Turn automated parameter trajectory recording on/off for this instance.
		virtual void setParameterHistoryRecording(bool aEnable);
		// Whether this instance is currently recording parameter trajectories.
		bool isParameterHistoryRecording() const;
		// Append the current parameter values to the trajectories. Called by the
		// engine after the parameters have been updated for a mix block.
		virtual void recordParameterHistory(time aTime);
		// Number of recorded points for one parameter's trajectory.
		unsigned int getParameterHistoryCount(unsigned int aAttributeId);
		// Copy out recorded trajectory points. Returns the number of points copied.
		// Pass NULL aPoints to query the required length; aMaxPoints bounds the copy.
		unsigned int getParameterHistory(unsigned int aAttributeId, FilterParameterPoint *aPoints, unsigned int aMaxPoints);
		// Drop recorded trajectory points (recording state is kept).
		virtual void clearParameterHistory();
		virtual ~FilterInstance();
	};

	class Filter
	{
	public:
		enum PARAMTYPE
		{
			FLOAT_PARAM = 0,
			INT_PARAM,
			BOOL_PARAM
		};
		Filter();
		virtual int getParamCount();
		virtual const char* getParamName(unsigned int aParamIndex);
		virtual unsigned int getParamType(unsigned int aParamIndex);
		virtual float getParamMax(unsigned int aParamIndex);
		virtual float getParamMin(unsigned int aParamIndex);

		virtual FilterInstance *createInstance() = 0;
		virtual ~Filter();
	};
};

#endif
