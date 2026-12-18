
#include "libs/ibxm/ibxm.h"

////////////////////////////////////////////////////////////////////////
// Audio sources

#define INVALID_AUDIO_SOURCE_INDEX U32_MAX

static u32 AllocateAudioSource(const Audio &audio)
{
	u32 oldestIndex = 0;

	for (u32 i = 0; i < ARRAY_COUNT(audio.sources); ++i)
	{
		if (audio.sources[i].state == AUDIO_STATE_IDLE)
		{
			return i;
		}
		else if ((i32)(audio.sources[i].handle - audio.sources[oldestIndex].handle) < 0)
		{
			oldestIndex = i;
		}
	}

	return oldestIndex;
}

static u32 FindAudioSource(const Audio &audio, u32 handle)
{
	if (handle != INVALID_AUDIO_HANDLE)
	{
		for (u32 i = 0; i < ARRAY_COUNT(audio.sources); ++i)
		{
			if (audio.sources[i].handle == handle)
			{
				return i;
			}
		}
	}

	return INVALID_AUDIO_SOURCE_INDEX;
}

////////////////////////////////////////////////////////////////////////
// Audio command queue

#define AUDIO_CMD_QUEUE_CAPACITY 64

enum AudioCmdType : u32
{
	AudioCmd_SourcePlay,
	AudioCmd_SourcePause,
	AudioCmd_SourceResume,
	AudioCmd_SourceStop,
	AudioCmd_MusicPlay,
	AudioCmd_MusicPause,
	AudioCmd_MusicStop,
	AudioCmd_StopAll,
	AudioCmd_PackageOpen,
	AudioCmd_PackageClose,
};

struct AudioCmd
{
	AudioCmdType type;
	union {
		u32 sourceHandle;
		u32 musicSkipTo;
	};
	union {
		AudioSourceClip clip;    // AudioCmd_SourcePlay
		FilePath packagePath;    // AudioCmd_PackageOpen
	};
};

struct AudioCmdQueue
{
	AudioCmd slots[AUDIO_CMD_QUEUE_CAPACITY];
	volatile_u32 writePos;
	volatile_u32 readPos;
};

static AudioCmdQueue sAudioCmdQueue = {};

// False only when the queue is full and the command was dropped.
static bool AudioCmdQueue_Push(const AudioCmd &cmd)
{
	bool pushed = true;

	if ( GetHost().hasAudioOutput )
	{
		AudioCmdQueue &queue = sAudioCmdQueue;
		if ( queue.writePos - queue.readPos < AUDIO_CMD_QUEUE_CAPACITY )
		{
			queue.slots[queue.writePos % AUDIO_CMD_QUEUE_CAPACITY] = cmd;
			FullWriteBarrier();
			queue.writePos = queue.writePos + 1;
		}
		else
		{
			LOG(Warning, "Audio command queue is full, dropping command %u\n", (u32)cmd.type);
			pushed = false;
		}
	}

	return pushed;
}

static void AudioCmdQueue_ProcessCommand(Audio &audio, const AudioCmd &cmd)
{
	switch (cmd.type)
	{
		case AudioCmd_SourcePlay: {
			const u32 sourceIndex = AllocateAudioSource(audio);
			audio.sources[sourceIndex].handle = cmd.sourceHandle;
			audio.sources[sourceIndex].clip = cmd.clip;
			audio.sources[sourceIndex].lastWriteSampleIndex = 0;
			audio.sources[sourceIndex].state = AUDIO_STATE_PLAYING;
			break;
		}
		case AudioCmd_SourcePause: {
			const u32 sourceIndex = FindAudioSource(audio, cmd.sourceHandle);
			if ( sourceIndex != INVALID_AUDIO_SOURCE_INDEX ) {
				if ( audio.sources[sourceIndex].state == AUDIO_STATE_PLAYING ) {
					audio.sources[sourceIndex].state = AUDIO_STATE_PAUSED;
				}
			}
			break;
		}
		case AudioCmd_SourceResume: {
			const u32 sourceIndex = FindAudioSource(audio, cmd.sourceHandle);
			if ( sourceIndex != INVALID_AUDIO_SOURCE_INDEX ) {
				if ( audio.sources[sourceIndex].state == AUDIO_STATE_PAUSED ) {
					audio.sources[sourceIndex].state = AUDIO_STATE_PLAYING;
				}
			}
			break;
		}
		case AudioCmd_SourceStop: {
			const u32 sourceIndex = FindAudioSource(audio, cmd.sourceHandle);
			if ( sourceIndex != INVALID_AUDIO_SOURCE_INDEX ) {
				audio.sources[sourceIndex] = {};
			}
			break;
		}
		case AudioCmd_MusicPlay:
			audio.musicState = AUDIO_STATE_PLAYING;
			break;
		case AudioCmd_MusicPause:
			audio.musicState = AUDIO_STATE_PAUSED;
			break;
		case AudioCmd_MusicStop:
			audio.musicState = AUDIO_STATE_IDLE;
			audio.musicBufferReadSampleIndex = cmd.musicSkipTo;
			break;
		case AudioCmd_StopAll:
			for (u32 i = 0; i < ARRAY_COUNT(audio.sources); ++i) {
				audio.sources[i] = {};
			}
			break;
		case AudioCmd_PackageOpen:
			CloseFile(audio.packageFile);
			audio.packageFile = OpenFile(cmd.packagePath.str, FileModeRead);
			if ( !audio.packageFile.isOpen ) {
				LOG(Warning, "Could not open %s for the audio mixer, packaged sounds will be silent\n", cmd.packagePath.str);
			}
			break;
		case AudioCmd_PackageClose:
			CloseFile(audio.packageFile);
			break;
	};
}

static void AudioCmdQueue_Process(Audio &audio)
{
	AudioCmdQueue &queue = sAudioCmdQueue;
    while (queue.readPos != queue.writePos)
    {
        const AudioCmd &cmd = queue.slots[queue.readPos % AUDIO_CMD_QUEUE_CAPACITY];
        AudioCmdQueue_ProcessCommand(audio, cmd);
        FullReadBarrier();
        queue.readPos = queue.readPos + 1;
    }
}


////////////////////////////////////////////////////////////////////////
// Audio system init

// At 48000 Hz, 2 channels, 2 bytes per mono sample, 1MB is about 6 seconds of audio

#define AUDIO_CHUNK_MEMORY MB(4)
#define AUDIO_MUSIC_MEMORY KB(256)
#define AUDIO_MODULE_MEMORY MB(2)

CT_ASSERT(IsPowerOfTwo(AUDIO_MUSIC_MEMORY / sizeof(i16)));

bool InitializeAudio(Audio &audio, Arena &globalArena)
{
	// Allocate audio chunks

	const u32 totalChunkCount = AUDIO_CHUNK_MEMORY / sizeof(AudioChunk);

	// Make sure we at least have as many audio chunks as twice the number of
	// simultaneos audio sources. This is needed because every sound is split
	// in sequences of chunks, so we play one and prefetch the next one.
	if (totalChunkCount < MAX_AUDIO_SOURCES * 2)
	{
		LOG(Error, "- totalChunkCount (%u) must be >= MAX_AUDIO_SOURCES * 2 (%u)\n", totalChunkCount, MAX_AUDIO_SOURCES * 2);
		return false;
	}

	AudioChunk *chunks = PushArray(globalArena, AudioChunk, totalChunkCount);
	if ( chunks == nullptr )
	{
		LOG(Error, "- Could not allocate memory for %u audio chunks\n", totalChunkCount);
		return false;
	}

	// Initialize doubly linked list of chunks

	for (u32 i = 0; i < totalChunkCount; ++i)
	{
		chunks[i].next = &chunks[i+1];
		chunks[i].prev = &chunks[i-1];
	}

	AudioChunk *first = &chunks[0];
	AudioChunk *last = &chunks[totalChunkCount-1];
	first->prev = &audio.audioChunkSentinel;
	last->next = &audio.audioChunkSentinel;
	audio.audioChunkSentinel.next = first;
	audio.audioChunkSentinel.prev = last;

	// Audio sources
	audio.nextSourceHandle = 1;

	// Allocate music buffer

	const u32 musicMonoSampleCount = AUDIO_MUSIC_MEMORY / sizeof(i16);
	audio.musicBuffer = PushArray(globalArena, i16, musicMonoSampleCount);
	audio.musicBufferSampleCount = musicMonoSampleCount;

	audio.musicBufferReadSampleIndex = 0;
	audio.musicBufferWriteSampleIndex = 0;
	audio.musicUnderrunCount = 0;

	// Mod track

	audio.moduleArena = PushSubArena(globalArena, AUDIO_MODULE_MEMORY, "MOD arena");

	audio.musicFile = {};

	// Initialized!

	FullWriteBarrier();
	audio.initialized = true;

	return true;
}



////////////////////////////////////////////////////////////////////////
// WAV file loading

#define QUAD_CHAR(a,b,c,d) ((a) | ((b)<<8) | ((c)<<16) | ((d)<<24))

enum RIFFCode
{
	RIFF_RIFF = QUAD_CHAR('R', 'I', 'F', 'F'),
	RIFF_WAVE = QUAD_CHAR('W', 'A', 'V', 'E'),
	RIFF_fmt  = QUAD_CHAR('f', 'm', 't', ' '),
	RIFF_data = QUAD_CHAR('d', 'a', 't', 'a'),
};

#pragma pack(push, 1)

struct WAVE_header
{
	u32 ChunkID;
	u32 ChunkSize;
	u32 Format;
};

struct WAVE_chunk
{
	u32 ID;
	u32 Size;
};

struct WAVE_fmt
{
	u16 AudioFormat;
	u16 NumChannels;
	u32 SampleRate;
	u32 ByteRate;
	u16 BlockAlign;
	u16 BitsPerSample;
	u16 cbSize;
	u16 ValidBitsPerSample;
	u32 ChannelMask;
	u8  SubFormat[16];
};

#pragma pack(pop)

#define WAVE_FORMAT_PCM 1
#define WAVE_FMT_PCM_SIZE 16
#define WAVE_FRAME_SIZE (2 * sizeof(i16))

static FILE *WAVOpen(const char *filename)
{
	// TODO(jesus): maybe revisit where MakePath is needed?
	const FilePath path = MakePath(AssetDir, filename);

	FILE *file = fopen(path.str, "rb");

	if ( file == nullptr ) { // try if filename is a filepath per se
		file = fopen(filename, "rb");
	}

	if ( file == nullptr ) {
		LOG(Warning, "Could not open sound file %s\n", filename);
	}

	return file;
}

// Leaves the file at the first byte of the data chunk. Sizes near I32_MAX are refused: fseek
// takes a 32-bit long on Windows, and a skip that wraps negative could loop forever.
static bool WAVReadHeaders(FILE *file, const char *filename, u32 &dataSize)
{
	WAVE_fmt fmt = {};
	bool foundFmt = false;
	bool foundData = false;
	bool valid = true;

	WAVE_header header = {};
	const size_t headerCount = fread(&header, sizeof(header), 1, file);
	if ( headerCount != 1 || header.ChunkID != RIFF_RIFF || header.Format != RIFF_WAVE ) {
		LOG(Warning, "Sound file %s is not a RIFF WAVE file\n", filename);
		valid = false;
	}

	while ( valid && !foundData )
	{
		WAVE_chunk chunk = {};
		const size_t chunkCount = fread(&chunk, sizeof(chunk), 1, file);
		if ( chunkCount != 1 ) {
			LOG(Warning, "Sound file %s has no data chunk\n", filename);
			valid = false;
		} else if ( chunk.Size > I32_MAX - 1 ) {
			LOG(Warning, "Sound file %s has a chunk of %u bytes\n", filename, chunk.Size);
			valid = false;
		} else if ( chunk.ID != RIFF_data ) {
			u32 skipSize = chunk.Size + (chunk.Size & 1);
			if ( chunk.ID == RIFF_fmt ) {
				if ( chunk.Size < WAVE_FMT_PCM_SIZE ) {
					LOG(Warning, "Sound file %s has a fmt chunk of only %u bytes\n", filename, chunk.Size);
					valid = false;
				} else {
					const u32 readSize = Min(chunk.Size, (u32)sizeof(fmt));
					const size_t fmtCount = fread(&fmt, readSize, 1, file);
					if ( fmtCount != 1 ) {
						LOG(Warning, "Sound file %s has a truncated fmt chunk\n", filename);
						valid = false;
					}
					foundFmt = true;
					skipSize -= readSize;
				}
			}
			if ( valid ) {
				const int seekResult = fseek(file, (long)skipSize, SEEK_CUR);
				if ( seekResult != 0 ) {
					LOG(Warning, "Sound file %s is truncated\n", filename);
					valid = false;
				}
			}
		} else if ( foundFmt ) { // chunkID == RIFF_data
			dataSize = chunk.Size - chunk.Size % WAVE_FRAME_SIZE;
			foundData = true;
		} else {
			LOG(Warning, "Sound file %s has its data chunk before its fmt chunk\n", filename);
			valid = false;
		}
	}

	if ( valid &&
	     ( fmt.AudioFormat != WAVE_FORMAT_PCM || fmt.SampleRate != 48000 ||
	       fmt.NumChannels != 2 || fmt.BitsPerSample != 16 ) ) {
		LOG(Warning, "Sound file %s is format %u, %u Hz, %u channels, %u bits: only 16-bit stereo PCM at 48000 Hz is supported\n",
			filename, (u32)fmt.AudioFormat, fmt.SampleRate, (u32)fmt.NumChannels, (u32)fmt.BitsPerSample);
		valid = false;
	}

	return valid;
}

bool LoadAudioClipFromWAVFile(const char *filename, Arena &arena, AudioClip &audioClip, void **outSamples)
{
	bool ok = false;

	FILE *file = WAVOpen(filename);
	if ( file != nullptr )
	{
		u32 dataSize = 0;
		if ( WAVReadHeaders(file, filename, dataSize) )
		{
			if ( outSamples == nullptr ) {
				ok = true;
			} else if ( dataSize <= arena.size - arena.used ) {
				void *data = PushSize(arena, dataSize);
				if ( fread(data, dataSize, 1, file) == 1 ) {
					*outSamples = data;
					ok = true;
				} else {
					LOG(Warning, "Sound file %s is truncated\n", filename);
				}
			} else {
				LOG(Warning, "Sound file %s does not fit in arena %s (%u bytes)\n", filename, arena.name, dataSize);
			}

			if ( ok ) {
				audioClip.filename = filename;
				audioClip.sampleSize = sizeof(i16);
				audioClip.samplingRate = 48000;
				audioClip.channelCount = 2;
				audioClip.sampleCount = dataSize / sizeof(i16);
			}
		}

		fclose(file);
	}

	return ok;
}

bool LoadAudioClipFromWAVFile(const char *filename, AudioClip &audioClip)
{
	Arena dummyArena = {};
	return LoadAudioClipFromWAVFile(filename, dummyArena, audioClip, nullptr);
}

bool LoadSamplesFromWAVFile(const char *filename, void *samples, u32 firstSampleIndex, u32 sampleCount)
{
	bool ok = false;
	const u64 readOffset = (u64)firstSampleIndex * sizeof(i16);
	const u64 readSize = (u64)sampleCount * sizeof(i16);

	FILE *file = WAVOpen(filename);
	if ( file != nullptr )
	{
		u32 dataSize = 0;
		if ( WAVReadHeaders(file, filename, dataSize) )
		{
			if ( readOffset + readSize <= dataSize )
			{
				if ( fseek(file, (long)readOffset, SEEK_CUR) == 0 )
				{
					if ( fread(samples, readSize, 1, file) == 1 ) {
						ok = true;
					} else {
						LOG(Warning, "Sound file %s is truncated\n", filename);
					}
				} else {
					LOG(Warning, "Could not seek to sample %u in sound file %s\n", firstSampleIndex, filename);
				}
			} else {
				LOG(Warning, "Sound file %s changed since its clip was created\n", filename);
			}
		}

		fclose(file);
	}

	if ( !ok ) {
		MemSet(samples, (u32)readSize, 0);
	}

	return ok;
}



////////////////////////////////////////////////////////////////////////
// MOD file loading

static i32 mixedSamples[48000/3];

// returns the number of mono samples loaded
static u32 LoadSamplesFromModFile(struct replay *replay, i16 *ring, u32 ringMask, u32 writeIndex)
{
	const i32 renderedFrameCount = replay_get_audio(replay, mixedSamples, 0);
	const u32 renderedSampleCount = (u32)renderedFrameCount * 2;
	ASSERT(renderedSampleCount <= ARRAY_COUNT(mixedSamples));

	for (u32 i = 0; i < renderedSampleCount; ++i)
	{
		ring[(writeIndex + i) & ringMask] = ClipI32ToI16( mixedSamples[i] );
	}

	return renderedSampleCount;
}



////////////////////////////////////////////////////////////////////////
// AudioClip and AudioSource management

AudioClip &GetAudioClip(ID id)
{
	ASSERT( Valid(id) );
	AudioClip &audioClip = *((AudioClip*)GetObject(id));
	return audioClip;
}

// Appends an audio clip and gives it its ID. Null when the array is full.
static AudioClip *PushAudioClip(Audio &audio, const AudioClip &desc)
{
	if ( audio.clipCount == MAX_AUDIO_CLIPS )
	{
		LOG(Warning, "Could not create audio clip, the audio clip array is full.\n");
		return nullptr;
	}

	AudioClip &audioClip = audio.clips[audio.clipCount++];
	audioClip = desc;

	BindID(&audioClip.id, &audioClip, ReflexID_AudioClip);

	return &audioClip;
}

ID CreateAudioClip(Audio &audio, const AudioClip &audioClipDesc)
{
	AudioClip *audioClip = PushAudioClip(audio, audioClipDesc);
	if ( !audioClip ) {
		LOG(Warning, "Could not load audio clip %s (no more space left for audio clips)\n", audioClipDesc.name);
		return {};
	}

	if ( IsAssetFromFile(audioClipDesc.flags) &&
		 !LoadAudioClipFromWAVFile(audioClipDesc.filename, *audioClip) )
	{
		LOG(Warning, "Could not load audio clip %s (not enough memory for audio clips)\n", audioClipDesc.filename);
		RemoveAudioClip(audioClip->id);
		return {};
	}

	return audioClip->id;
}

ID GetOrCreateAudioClip(Audio &audio, const AudioClip &desc)
{
	ID id = {};
	for (u32 i = 0; i < audio.clipCount; ++i)
	{
		const AudioClip &clipDesc = audio.clips[i];
		if ( !( desc.flags & AssetFlag_DontSave ) && StrEq(desc.name, clipDesc.name)) {
			id = clipDesc.id;
			break;
		}
	}

	if ( !id )
	{
		id = CreateAudioClip(audio, desc);
	}
	return id;
}

void RemoveAudioClip(ID id)
{
	if (id)
	{
		GetAudioClip(id).id = {};
		Invalidate(id);
	}
}

void CompactAudio(Audio &audio)
{
	COMPACT_ARRAY_BY_ID(AudioClip, audio.clips, audio.clipCount, id, nullptr, nullptr, nullptr);

	COMPACT_ARRAY_BY_ID(MusicFile, audio.musicFiles, audio.musicFileCount, id, nullptr, nullptr, nullptr);
}

u32 PlayAudioClip(Audio &audio, ID clipId)
{
	u32 handle = INVALID_AUDIO_HANDLE;

	if (clipId)
	{
		if (audio.nextSourceHandle == INVALID_AUDIO_HANDLE) {
			audio.nextSourceHandle++;
		}
		handle = audio.nextSourceHandle++;

		const AudioClip &audioClip = GetAudioClip(clipId);

		AudioCmd cmd = { .type = AudioCmd_SourcePlay, .sourceHandle = handle };
		cmd.clip.clipKey = clipId.slot;
		cmd.clip.sampleCount = audioClip.sampleCount;
		cmd.clip.packageOffset = audioClip.location.offset;
		cmd.clip.fromPackage = IsAssetFromPackage(audioClip.flags);
		if ( audioClip.filename ) {
			StrCopyN(cmd.clip.filename.str, audioClip.filename, MAX_PATH_LENGTH - 1);
		}

		AudioCmdQueue_Push(cmd);
	}
	else
	{
		LOG(Warning, "Cannot play an invalid audio clip\n");
	}

	return handle;
}

void PauseAudioSource(u32 handle)
{
	if ( handle != INVALID_AUDIO_HANDLE )
	{
		AudioCmd cmd = { .type = AudioCmd_SourcePause, .sourceHandle = handle };
		AudioCmdQueue_Push(cmd);
	}
}

void ResumeAudioSource(u32 handle)
{
	if ( handle != INVALID_AUDIO_HANDLE )
	{
		AudioCmd cmd = { .type = AudioCmd_SourceResume, .sourceHandle = handle };
		AudioCmdQueue_Push(cmd);
	}
}

void StopAudioSource(u32 handle)
{
	if ( handle != INVALID_AUDIO_HANDLE )
	{
		AudioCmd cmd = { .type = AudioCmd_SourceStop, .sourceHandle = handle };
		AudioCmdQueue_Push(cmd);
	}
}



////////////////////////////////////////////////////////////////////////
// Music pre-render

void PreRenderMusic(Audio &audio)
{
	Clock beginClock = GetClock();

	if ( audio.musicState == AUDIO_STATE_PLAYING && audio.moduleReplay != nullptr )
	{
		struct replay *replay = audio.moduleReplay;

		const u32 mask = audio.musicBufferSampleCount - 1;
		const u32 maxTickSampleCount = ARRAY_COUNT(mixedSamples);
		const u32 maxAheadSampleCount = 48000 * 2;
		const float budgetSeconds = 0.007f;
		ASSERT(maxAheadSampleCount + maxTickSampleCount <= audio.musicBufferSampleCount);

		u32 writeIndex = audio.musicBufferWriteSampleIndex;

		while ( GetSecondsElapsed(beginClock, GetClock()) < budgetSeconds )
		{
			const u32 readIndex = audio.musicBufferReadSampleIndex;
			const u32 unreadSampleCount = writeIndex - readIndex;
			ASSERT(unreadSampleCount <= audio.musicBufferSampleCount);

			const u32 freeSampleCount = audio.musicBufferSampleCount - unreadSampleCount;
			if ( unreadSampleCount >= maxAheadSampleCount || freeSampleCount < maxTickSampleCount )
			{
				break;
			}

			const u32 loadedSampleCount = LoadSamplesFromModFile(replay, audio.musicBuffer, mask, writeIndex);
			writeIndex += loadedSampleCount;

			FullWriteBarrier();
			audio.musicBufferWriteSampleIndex = writeIndex;

			if ( loadedSampleCount == 0 )
			{
				break;
			}
		}
	}
}

////////////////////////////////////////////////////////////////////////
// Audio mixer

void RenderAudio(Audio &audio, AudioBuffer &audioBuffer)
{
	if (!audio.initialized) {
		return;
	}

	if ( audioBuffer.frameCount == 0 ) {
		return;
	}

	AudioCmdQueue_Process(audio);

	Scratch scratch;

	f32 *realSamples = PushArray(scratch.arena, f32, audioBuffer.frameCount * 2 );

	// Clear sound buffer
	f32 *samplePtr = realSamples;
	for (u32 i = 0; i < audioBuffer.frameCount; ++i)
	{
		*samplePtr++ = 0.0f;
		*samplePtr++ = 0.0f;
	}

	// Render music
	if ( audio.musicState == AUDIO_STATE_PLAYING )
	{
		const u32 writeIndex = audio.musicBufferWriteSampleIndex;
		const u32 readIndex = audio.musicBufferReadSampleIndex;
		FullReadBarrier();

		const u32 mask = audio.musicBufferSampleCount - 1;
		const u32 neededSampleCount = audioBuffer.frameCount * 2;
		const u32 unreadSampleCount = writeIndex - readIndex;
		const u32 readSampleCount = Min(neededSampleCount, unreadSampleCount);
		// An empty ring is not counted: the first callbacks after MusicPlay or MusicResume
		// always find one, since PreRenderMusic only starts once the mixer is PLAYING.
		if ( unreadSampleCount > 0 && unreadSampleCount < neededSampleCount ) {
			audio.musicUnderrunCount = audio.musicUnderrunCount + 1;
		}
		f32 *dstSample = realSamples;
		for (u32 i = 0; i < readSampleCount; ++i)
		{
			*dstSample++ = (f32)audio.musicBuffer[(readIndex + i) & mask];
		}

		FullReadBarrier();

		audio.musicBufferReadSampleIndex = readIndex + readSampleCount;
	}


	// Render audio clips
	for (u32 sourceIndex = 0; sourceIndex < ARRAY_COUNT(audio.sources); ++sourceIndex)
	{
		AudioSource &audioSource = audio.sources[sourceIndex];

		if ( audioSource.state == AUDIO_STATE_PLAYING )
		{
			const AudioSourceClip &sourceClip = audioSource.clip;
			bool finished = sourceClip.sampleCount == 0;

			if ( !finished )
			{
				const u32 chunkCount = (sourceClip.sampleCount - 1) / AUDIO_CHUNK_SAMPLE_COUNT + 1;
				const u32 currChunkIndex = audioSource.lastWriteSampleIndex / AUDIO_CHUNK_SAMPLE_COUNT;
				const u32 nextChunkIndex = Min(currChunkIndex + 1, chunkCount - 1);

				const u32 chunkIndices[] = { currChunkIndex, nextChunkIndex };
				const u32 prefetchChunkCount = nextChunkIndex - currChunkIndex + 1;
				ASSERT(prefetchChunkCount <= 2);

				u32 requestedSampleCount = audioBuffer.frameCount * 2;

				f32 *dstSample = realSamples;

				for (u32 prefetchIndex = 0; prefetchIndex < prefetchChunkCount; ++prefetchIndex)
				{
					const u32 chunkIndex = chunkIndices[prefetchIndex];
					const u32 firstSampleIndex = chunkIndex * AUDIO_CHUNK_SAMPLE_COUNT;

					// Search chunk
					AudioChunk *chunk = audio.audioChunkSentinel.next;
					AudioChunk *end = &audio.audioChunkSentinel;
					while (chunk != end)
					{
						if ( sourceClip.clipKey == chunk->clipKey && chunkIndex == chunk->index ) {
							break;
						}
						chunk = chunk->next;
					}

					// No chunk found, get LRU and populate it
					if ( chunk == end )
					{
						chunk = audio.audioChunkSentinel.prev;
						chunk->clipKey = sourceClip.clipKey;
						chunk->index = chunkIndex;

						const u32 chunkSampleCount = Min(AUDIO_CHUNK_SAMPLE_COUNT, sourceClip.sampleCount - firstSampleIndex);
						if ( sourceClip.fromPackage )
						{
							const bool seeked = FileSeek(audio.packageFile, sourceClip.packageOffset + firstSampleIndex * sizeof(i16));
							bool read = false;
							if ( seeked ) {
								read = ReadFromFile(audio.packageFile, chunk->samples, chunkSampleCount * sizeof(i16));
							}
							if ( !read ) {
								MemSet(chunk->samples, chunkSampleCount * sizeof(i16), 0);
							}
						}
						else
						{
							LoadSamplesFromWAVFile(sourceClip.filename.str, chunk->samples, firstSampleIndex, chunkSampleCount);
						}
					}

					// Remove chunk from the list
					chunk->next->prev = chunk->prev;
					chunk->prev->next = chunk->next;
					// Put it back first in the list
					chunk->next = audio.audioChunkSentinel.next;
					chunk->prev = &audio.audioChunkSentinel;
					chunk->next->prev = chunk;
					chunk->prev->next = chunk;

					// Copy requested samples from chunk to real samples
					const i16 *srcSample = chunk->samples + audioSource.lastWriteSampleIndex - firstSampleIndex;

					const u32 remainingClipSampleCount = sourceClip.sampleCount - audioSource.lastWriteSampleIndex;
					const u32 remainingChunkSampleCount = firstSampleIndex + AUDIO_CHUNK_SAMPLE_COUNT - audioSource.lastWriteSampleIndex;
					const u32 remainingSampleCount = Min(remainingClipSampleCount, remainingChunkSampleCount);
					const u32 sampleCount = Min(remainingSampleCount, requestedSampleCount);

					for (u32 sampleIndex = 0; sampleIndex < sampleCount; ++sampleIndex)
					{
						*dstSample += (f32)*srcSample;
						dstSample++;
						srcSample++;
					}

					audioSource.lastWriteSampleIndex += sampleCount;
					if (audioSource.lastWriteSampleIndex >= sourceClip.sampleCount)
					{
						finished = true;
					}

					requestedSampleCount -= sampleCount;
				}
			}

			if ( finished )
			{
				audioSource = {};
			}
		}
	}

	// Convert f32 samples back to i16 samples
	f32 *srcSample = realSamples;
	i16 *dstSample = audioBuffer.samples;
	for (u32 i = 0; i < audioBuffer.frameCount; ++i)
	{
		*dstSample++ = (i16)Clamp(*srcSample++, -32768.0f, 32767.0f);
		*dstSample++ = (i16)Clamp(*srcSample++, -32768.0f, 32767.0f);
	}
}


////////////////////////////////////////////////////////////////////////
// MOD music  tracks

MusicFile &GetMusicFile(ID id)
{
	ASSERT( Valid(id) );
	MusicFile &musicFile = *((MusicFile*)GetObject(id));
	return musicFile;
}

// Appends a music file and gives it its ID. Null when the array is full.
static MusicFile *PushMusicFile(Audio &audio, const MusicFile &desc)
{
	if ( audio.musicFileCount == MAX_MUSIC_FILES )
	{
		LOG(Warning, "Could not create music file, the music file array is full.\n");
		return nullptr;
	}

	MusicFile &musicFile = audio.musicFiles[audio.musicFileCount++];
	musicFile = desc;

	BindID(&musicFile.id, &musicFile, ReflexID_MusicFile);

	return &musicFile;
}

ID CreateMusicFile(Audio &audio, const MusicFile &musicFileDesc)
{
	MusicFile *musicFile = PushMusicFile(audio, musicFileDesc);
	if ( !musicFile ) {
		LOG(Warning, "Could not load music file %s (no more space left for music files)\n", musicFileDesc.name);
		return {};
	}

	return musicFile->id;
}

ID GetOrCreateMusicFile(Audio &audio, const MusicFile &desc)
{
	ID id = {};
	for (u32 i = 0; i < audio.musicFileCount; ++i)
	{
		const MusicFile &musicDesc = audio.musicFiles[i];
		if ( !( desc.flags & AssetFlag_DontSave ) && StrEq(desc.name, musicDesc.name)) {
			id = musicDesc.id;
			break;
		}
	}

	if ( !id )
	{
		id = CreateMusicFile(audio, desc);
	}
	return id;
}

void DestroyMusicFile(ID id)
{
	if ( id )
	{
		GetMusicFile(id).id = {};
		Invalidate(id);
	}
}

void MusicPlay(Engine &engine, ID musicId)
{
	Audio &audio = engine.audio;

	if (!musicId) {
		return;
	}

	if (musicId != audio.musicFile)
	{
		MusicStop(audio);

		ResetArena( audio.moduleArena );
		audio.moduleReplay = nullptr;

		MusicFile &musicFile = GetMusicFile(musicId);
		DataChunk chunk = {};

		if ( IsAssetFromFile(musicFile.flags) )
		{
			const char *filename = musicFile.filename;
			FilePath filePath = MakePath( AssetDir, filename );
			DataChunk *chunkPtr = PushFile( audio.moduleArena, filePath.str );
			if ( !chunkPtr ) {
				LOG(Warning, "Could not read music file %s (missing, empty or unreadable)\n", filePath.str);
			} else if ( !chunkPtr->bytes ) {
				LOG(Warning, "Could not load music file %s (not enough space in the MOD arena)\n", filename);
			} else {
				chunk = *chunkPtr;
			}
		}
		else
		{
			byte *bytes = PushArray(audio.moduleArena, byte, musicFile.location.size);
			if ( !bytes ) {
				LOG(Warning, "Could not load music file %s (not enough space in the MOD arena)\n", musicFile.name);
			} else {
				const bool seeked = FileSeek(engine.package.file, musicFile.location.offset);
				bool read = false;
				if ( seeked ) {
					read = ReadFromFile(engine.package.file, bytes, musicFile.location.size);
				}
				if ( read ) {
					chunk.bytes = bytes;
					chunk.size = musicFile.location.size;
				} else {
					LOG(Warning, "Could not read music file %s from the package\n", musicFile.name);
				}
			}
		}

		if ( chunk.bytes )
		{
			char message[64];
			struct data data;
			data.buffer = (char*)chunk.bytes;
			data.length = chunk.size;
			struct module *module = module_load(&data, message, &audio.moduleArena);

			if (module)
			{
				struct replay *replay = new_replay(module, 48000, 1, &audio.moduleArena);

				if (replay)
				{
					audio.moduleReplay = replay;
					audio.musicFile = musicId;
				}
				else
				{
					LOG(Warning, "Could not create music file replay\n");
					ResetArena(audio.moduleArena);
				}
			}
			else
			{
				LOG(Warning, "Could not load music file: %s\n", message);
				ResetArena(audio.moduleArena);
			}
		}
	}

	if ( audio.moduleReplay != nullptr )
	{
		AudioCmd cmd = { .type = AudioCmd_MusicPlay };
		AudioCmdQueue_Push(cmd);
	}
}

void MusicPause()
{
	AudioCmd cmd = { .type = AudioCmd_MusicPause };
	AudioCmdQueue_Push(cmd);
}

void MusicStop(Audio &audio)
{
	audio.musicFile = {};

	if ( audio.moduleReplay != nullptr ) {
		replay_set_sequence_pos( audio.moduleReplay, 0 );
		AudioCmd cmd = { .type = AudioCmd_MusicStop, .musicSkipTo = audio.musicBufferWriteSampleIndex };
		AudioCmdQueue_Push(cmd);
	}
}

bool MusicIsPlaying(const Audio &audio)
{
	return audio.musicState == AUDIO_STATE_PLAYING;
}

void AudioStopAll(Audio &audio)
{
	MusicStop(audio);

	const AudioCmd cmd = { .type = AudioCmd_StopAll };
	AudioCmdQueue_Push(cmd);
}

void AudioOpenPackage(const char *filepath)
{
	AudioCmd cmd = { .type = AudioCmd_PackageOpen };
	StrCopyN(cmd.packagePath.str, filepath, MAX_PATH_LENGTH - 1);
	if ( !AudioCmdQueue_Push(cmd) ) {
		LOG(Warning, "Could not ask the audio mixer to open %s, packaged sounds will be silent\n", filepath);
	}
}

void AudioClosePackage()
{
	const AudioCmd cmd = { .type = AudioCmd_PackageClose };
	if ( !AudioCmdQueue_Push(cmd) ) {
		LOG(Warning, "Could not ask the audio mixer to close the package\n");
	}
}

