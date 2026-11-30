/*
SoLoud audio engine
Copyright (c) 2013-2015 Jari Komppa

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

#include "soloud.h"

// Voice group operations

namespace SoLoud
{
	// Create a voice group. Returns 0 if unable (out of voice groups / out of memory)
	handle Soloud::createVoiceGroup()
	{
		lockAudioMutex_internal();

		unsigned int i;
		// Check if there's any deleted voice groups and re-use if found
		for (i = 0; i < mVoiceGroupCount; i++)
		{
			if (mVoiceGroup[i] == NULL)
			{
				mVoiceGroup[i] = new unsigned int[17];
				if (mVoiceGroup[i] == NULL)
				{
					unlockAudioMutex_internal();
					return 0;
				}
				mVoiceGroup[i][0] = 16;
				mVoiceGroup[i][1] = 0;
				mVoiceGroupSampleCutoff[i] = 0;
				mVoiceGroupSampleCutoffLength[i] = 0;
				unlockAudioMutex_internal();
				return 0xfffff000 | i;
			}
		}
		if (mVoiceGroupCount == 4096)
		{
			unlockAudioMutex_internal();
			return 0;
		}
		unsigned int oldcount = mVoiceGroupCount;
		unsigned int newcount = (mVoiceGroupCount == 0) ? 8 : mVoiceGroupCount * 2;
		unsigned int **vg = new unsigned int * [newcount];
		double *cutoff = new double[newcount];
		double *cutoffstart = new double[newcount];
		if (vg == NULL || cutoff == NULL || cutoffstart == NULL)
		{
			delete[] vg;
			delete[] cutoff;
			delete[] cutoffstart;
			unlockAudioMutex_internal();
			return 0;
		}
		for (i = 0; i < oldcount; i++)
		{
			vg[i] = mVoiceGroup[i];
			cutoff[i] = mVoiceGroupSampleCutoff[i];
			cutoffstart[i] = mVoiceGroupSampleCutoffLength[i];
		}

		for (; i < newcount; i++)
		{
			vg[i] = NULL;
			cutoff[i] = 0;
			cutoffstart[i] = 0;
		}

		delete[] mVoiceGroup;
		delete[] mVoiceGroupSampleCutoff;
		delete[] mVoiceGroupSampleCutoffLength;
		mVoiceGroup = vg;
		mVoiceGroupSampleCutoff = cutoff;
		mVoiceGroupSampleCutoffLength = cutoffstart;
		mVoiceGroupCount = newcount;
		i = oldcount;
		mVoiceGroup[i] = new unsigned int[17];
		if (mVoiceGroup[i] == NULL)
		{
			unlockAudioMutex_internal();
			return 0;
		}
		mVoiceGroup[i][0] = 16;
		mVoiceGroup[i][1] = 0;
		unlockAudioMutex_internal();
		return 0xfffff000 | i;
	}

	// Destroy a voice group.
	result Soloud::destroyVoiceGroup(handle aVoiceGroupHandle)
	{
		if (!isVoiceGroup(aVoiceGroupHandle))
			return INVALID_PARAMETER;
		int c = aVoiceGroupHandle & 0xfff;

		lockAudioMutex_internal();
		// Destroying a group leaves its voices alone, so cancel any pending shared
		// fade-out on the members: they continue playing to their own natural end.
		if (mVoiceGroup[c] != NULL)
		{
			handle *h = mVoiceGroup[c] + 1;
			while (*h)
			{
				int ch = getVoiceFromHandle_internal(*h);
				if (ch != -1)
				{
					mVoice[ch]->mSampleCutoffRemaining = -1;
					mVoice[ch]->mSampleCutoffLength = -1;
				}
				h++;
			}
		}
		delete[] mVoiceGroup[c];
		mVoiceGroup[c] = NULL;
		mVoiceGroupSampleCutoff[c] = 0;
		mVoiceGroupSampleCutoffLength[c] = 0;
		unlockAudioMutex_internal();
		return SO_NO_ERROR;
	}

	// Add a voice handle to a voice group
	result Soloud::addVoiceToGroup(handle aVoiceGroupHandle, handle aVoiceHandle)
	{
		if (!isVoiceGroup(aVoiceGroupHandle))
			return INVALID_PARAMETER;
		
		// Don't consider adding invalid voice handles as an error, since the voice may just have ended.
		if (!isValidVoiceHandle(aVoiceHandle))
			return SO_NO_ERROR;

		trimVoiceGroup_internal(aVoiceGroupHandle);

		int c = aVoiceGroupHandle & 0xfff;
		unsigned int i;

		lockAudioMutex_internal();

		// A voice joining a group with an active shared cutoff inherits the group's
		// fade-out end point, so it fades out together with the existing members.
		int newvoice = getVoiceFromHandle_internal(aVoiceHandle);
		if (newvoice != -1)
		{
			mVoice[newvoice]->mSampleCutoffRemaining = mVoiceGroupSampleCutoff[c];
			mVoice[newvoice]->mSampleCutoffLength = mVoiceGroupSampleCutoffLength[c];
		}

		for (i = 1; i < mVoiceGroup[c][0]; i++)
		{
			if (mVoiceGroup[c][i] == aVoiceHandle)
			{
				unlockAudioMutex_internal();
				return SO_NO_ERROR; // already there
			}

			if (mVoiceGroup[c][i] == 0)
			{
				mVoiceGroup[c][i] = aVoiceHandle;
				mVoiceGroup[c][i + 1] = 0;
				
				unlockAudioMutex_internal();
				return SO_NO_ERROR;
			}
		}
		
		// Full group, allocate more memory
		unsigned int * n = new unsigned int[mVoiceGroup[c][0] * 2 + 1];
		if (n == NULL)
		{
			unlockAudioMutex_internal();
			return OUT_OF_MEMORY;
		}
		for (i = 0; i < mVoiceGroup[c][0]; i++)
			n[i] = mVoiceGroup[c][i];
		n[n[0]] = aVoiceHandle;
		n[n[0]+1] = 0;
		n[0] *= 2;
		delete[] mVoiceGroup[c];
		mVoiceGroup[c] = n;
		unlockAudioMutex_internal();
		return SO_NO_ERROR;
	}

	// Is this handle a valid voice group?
	bool Soloud::isVoiceGroup(handle aVoiceGroupHandle)
	{
		if ((aVoiceGroupHandle & 0xfffff000) != 0xfffff000)
			return 0;
		unsigned int c = aVoiceGroupHandle & 0xfff;
		if (c >= mVoiceGroupCount)
			return 0;

		lockAudioMutex_internal();
		bool res = mVoiceGroup[c] != NULL;		
		unlockAudioMutex_internal();

		return res;
	}

	// Is this voice group empty?
	bool Soloud::isVoiceGroupEmpty(handle aVoiceGroupHandle)
	{
		// If not a voice group, yeah, we're empty alright..
		if (!isVoiceGroup(aVoiceGroupHandle))
			return 1;
		trimVoiceGroup_internal(aVoiceGroupHandle);
		int c = aVoiceGroupHandle & 0xfff;

		lockAudioMutex_internal();
		bool res = mVoiceGroup[c][1] == 0;
		unlockAudioMutex_internal();

		return res;
	}

	// Remove all non-active voices from group
	void Soloud::trimVoiceGroup_internal(handle aVoiceGroupHandle)
	{
		if (!isVoiceGroup(aVoiceGroupHandle))
			return;
		int c = aVoiceGroupHandle & 0xfff;

		lockAudioMutex_internal();
		// empty group
		if (mVoiceGroup[c][1] == 0)
		{
			unlockAudioMutex_internal();
			return;
		}

		unsigned int i;
		// first item in voice group is number of allocated indices
		for (i = 1; i < mVoiceGroup[c][0]; i++)
		{
			// If we hit a voice in the group that's not set, we're done
			if (mVoiceGroup[c][i] == 0) 
			{
				unlockAudioMutex_internal();
				return;
			}
			
			unlockAudioMutex_internal();
			while (!isValidVoiceHandle(mVoiceGroup[c][i])) // function locks mutex, so we need to unlock it before the call
			{
				lockAudioMutex_internal();
				// current index is an invalid handle, move all following handles backwards
				unsigned int j;
				for (j = i; j < mVoiceGroup[c][0] - 1; j++)
				{
					mVoiceGroup[c][j] = mVoiceGroup[c][j + 1];
					// not a full group, we can stop copying
					if (mVoiceGroup[c][j] == 0)
						break;
				}
				// be sure to mark the last one as unused in any case
				mVoiceGroup[c][mVoiceGroup[c][0] - 1] = 0;
				// did we end up with an empty group? we're done then
				if (mVoiceGroup[c][i] == 0)
				{
					unlockAudioMutex_internal();
					return;
				}
				unlockAudioMutex_internal();
			}
			lockAudioMutex_internal();
		}
		unlockAudioMutex_internal();
	}

	handle *Soloud::voiceGroupHandleToArray_internal(handle aVoiceGroupHandle) const
	{
		if ((aVoiceGroupHandle & 0xfffff000) != 0xfffff000)
			return NULL;
		unsigned int c = aVoiceGroupHandle & 0xfff;
		if (c >= mVoiceGroupCount)
			return NULL;
		if (mVoiceGroup[c] == NULL)
			return NULL;
		return mVoiceGroup[c] + 1;
	}

	unsigned int Soloud::voiceGroupSampleCutoff_internal(handle aVoiceGroupHandle) const
	{
		if ((aVoiceGroupHandle & 0xfffff000) != 0xfffff000)
			return 0;
		unsigned int c = aVoiceGroupHandle & 0xfff;
		if (c >= mVoiceGroupCount)
			return 0;
		if (mVoiceGroup[c] == NULL)
			return 0;
		if (mVoiceGroupSampleCutoff[c] <= 0)
			return 0;
		if (mVoiceGroupSampleCutoff[c] > 0xffffffffu)
			return 0xffffffffu;
		return (unsigned int)mVoiceGroupSampleCutoff[c];
	}

	unsigned int Soloud::setVoiceGroupSampleCutoff(handle aVoiceGroupHandle, unsigned int aSamples)
	{
		if (!isVoiceGroup(aVoiceGroupHandle))
			return 0;
		unsigned int c = aVoiceGroupHandle & 0xfff;

		lockAudioMutex_internal();
		if (mVoiceGroup[c] == NULL)
		{
			unlockAudioMutex_internal();
			return 0;
		}

		// Store the shared cutoff on the group: aSamples until silence, with the fade
		// spanning exactly that window. Members already playing are aligned to the same
		// end point, and later joiners pick up the group's remaining time, so one member
		// ending (or its slot being reused) cannot move the shared fade-out end point.
		mVoiceGroupSampleCutoff[c] = (double)aSamples;
		mVoiceGroupSampleCutoffLength[c] = (double)aSamples;
		unlockAudioMutex_internal();

		applyVoiceGroupSampleCutoff_internal(aVoiceGroupHandle);
		return aSamples;
	}

	unsigned int Soloud::getVoiceGroupSampleCutoff(handle aVoiceGroupHandle)
	{
		lockAudioMutex_internal();
		unsigned int v = voiceGroupSampleCutoff_internal(aVoiceGroupHandle);
		unlockAudioMutex_internal();
		return v;
	}

	// Copy the group's shared cutoff state onto every member voice. Called with the
	// audio mutex unlocked; takes the mutex itself.
	void Soloud::applyVoiceGroupSampleCutoff_internal(handle aVoiceGroupHandle)
	{
		lockAudioMutex_internal();
		unsigned int c = aVoiceGroupHandle & 0xfff;
		double remaining;
		double length;
		if (c < mVoiceGroupCount && mVoiceGroup[c] != NULL && mVoiceGroupSampleCutoff[c] > 0)
		{
			remaining = mVoiceGroupSampleCutoff[c];
			length = mVoiceGroupSampleCutoffLength[c];
		}
		else
		{
			remaining = -1;
			length = -1;
		}

		handle *h = voiceGroupHandleToArray_internal(aVoiceGroupHandle);
		if (h != NULL)
		{
			while (*h)
			{
				int ch = getVoiceFromHandle_internal(*h);
				if (ch != -1)
				{
					mVoice[ch]->mSampleCutoffRemaining = remaining;
					mVoice[ch]->mSampleCutoffLength = length;
				}
				h++;
			}
		}
		unlockAudioMutex_internal();
	}

}
