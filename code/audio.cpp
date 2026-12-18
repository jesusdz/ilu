
#include "libs/ibxm/ibxm.h"

////////////////////////////////////////////////////////////////////////
// Audio sources

#define INVALID_AUDIO_CLIP U32_MAX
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
};

struct AudioCmd
{
	AudioCmdType type;
	union {
		u32 sourceHandle;
		u32 musicSkipTo;
	};
	AudioSourceClip clip;
};

struct AudioCmdQueue
{
	AudioCmd slots[AUDIO_CMD_QUEUE_CAPACITY];
	volatile_u32 writePos;
	volatile_u32 readPos;
};

static AudioCmdQueue sAudioCmdQueue = {};

static void AudioCmdQueue_Push(AudioCmd cmd)
{
	if ( !GetHost().hasAudioOutput ) {
		return; // No audio device: nothing would ever process the command
	}

	AudioCmdQueue &queue = sAudioCmdQueue;
	ASSERT( queue.writePos - queue.readPos < AUDIO_CMD_QUEUE_CAPACITY );
	queue.slots[queue.writePos % AUDIO_CMD_QUEUE_CAPACITY] = cmd;
	FullWriteBarrier();
	queue.writePos = queue.writePos + 1;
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
#define AUDIO_MUSIC_MEMORY MB(4)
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

#define QUAD_CHAR(a,b,c,d) (a) | (b<<8) | (c<<16) | (d<<24)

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

bool LoadAudioClipFromWAVFile(const char *filename, Arena &arena, AudioClip &audioClip, void **outSamples)
{
	// TODO(jesus): maybe revisit where MakePath is needed?
	FilePath path = MakePath(AssetDir, filename);

	FILE *file = fopen(path.str, "rb");

	if ( file == nullptr ) { // try if filename is a filepath per se
		file = fopen(filename, "rb");
	}

	if (file != nullptr)
	{
		WAVE_header Header;
		WAVE_chunk Chunk;
		WAVE_fmt Fmt;
		u32 dataSize;
		void *data = nullptr;

		fread(&Header, sizeof(Header), 1, file);
		ASSERT(Header.ChunkID == RIFF_RIFF); // "RIFF"
		ASSERT(Header.Format == RIFF_WAVE); // "WAVE"

		while (1)
		{
			fread(&Chunk, sizeof(Chunk), 1, file);
			if (feof(file)) {
				break;
			}

			switch (Chunk.ID)
			{
				case RIFF_fmt:
					fread(&Fmt, Chunk.Size, 1, file);
					ASSERT(Fmt.AudioFormat == 1); // 1 means PCM
					ASSERT(Fmt.SampleRate == 48000);
					ASSERT(Fmt.NumChannels == 2);
					ASSERT(Fmt.BitsPerSample == 16);
					break;
				case RIFF_data:
					ASSERT(data == nullptr);
					dataSize = Chunk.Size;
					if (outSamples != nullptr)
					{
						data = PushSize(arena, dataSize);
						ASSERT(data != nullptr);
						fread(data, dataSize, 1, file);
						*outSamples = data;
					}
					else
					{
						fseek(file, dataSize, SEEK_CUR);
					}
					break;
				default:
					ASSERT(Chunk.Size > 0);
					fseek(file, Chunk.Size, SEEK_CUR);
					break;
			}
		}

		audioClip.filename = filename;
		audioClip.sampleSize = Fmt.BitsPerSample / 8;
		audioClip.samplingRate = Fmt.SampleRate;
		audioClip.channelCount = Fmt.NumChannels;
		audioClip.sampleCount = dataSize / audioClip.sampleSize;

		fclose(file);
		return true;
	}
	else
	{
		LOG(Warning, "Could not load sound file %s\n", filename);
		return false;
	}
}

bool LoadAudioClipFromWAVFile(const char *filename, AudioClip &audioClip)
{
	Arena dummyArena = {};
	return LoadAudioClipFromWAVFile(filename, dummyArena, audioClip, nullptr);
}

bool LoadSamplesFromWAVFile(const char *filename, void *samples, u32 firstSampleIndex, u32 sampleCount)
{
	FilePath path = MakePath(AssetDir, filename);

	FILE *file = fopen(path.str, "rb");
	if (file != nullptr)
	{
		WAVE_header Header;
		WAVE_chunk Chunk;
		WAVE_fmt Fmt;
		const u32 dataOffset = firstSampleIndex * sizeof(i16);
		const u32 dataSize = sampleCount * sizeof(i16);;

		fread(&Header, sizeof(Header), 1, file);
		ASSERT(Header.ChunkID == RIFF_RIFF); // "RIFF"
		ASSERT(Header.Format == RIFF_WAVE); // "WAVE"

		bool keepReading = true;

		while (keepReading)
		{
			fread(&Chunk, sizeof(Chunk), 1, file);
			if (feof(file)) {
				break;
			}

			switch (Chunk.ID)
			{
				case RIFF_fmt:
					fread(&Fmt, Chunk.Size, 1, file);
					ASSERT(Fmt.AudioFormat == 1); // 1 means PCM
					ASSERT(Fmt.SampleRate == 48000);
					ASSERT(Fmt.NumChannels == 2);
					ASSERT(Fmt.BitsPerSample == 16);
					break;
				case RIFF_data:
					ASSERT( dataOffset + dataSize <= Chunk.Size );
					fseek(file, dataOffset, SEEK_CUR);
					fread(samples, dataSize, 1, file);
					keepReading = false;
					break;
				default:
					ASSERT(Chunk.Size > 0);
					fseek(file, Chunk.Size, SEEK_CUR);
					break;
			}
		}

		fclose(file);
		return true;
	}
	else
	{
		LOG(Warning, "Could not load sound file %s\n", filename);
		return false;
	}
}

static i32 mixedSamples[48000/3];

void LoadSamplesFromModFile(struct replay *replay, void *samples, u32 firstSampleIndex, u32 sampleCount)
{
	ASSERT(firstSampleIndex % 2 == 0);
	ASSERT(sampleCount % 2 == 0);
	i32 stereoSampleCount = U32ToI32(sampleCount/2);
	i32 firstStereoSample = U32ToI32(firstSampleIndex/2);
	i32 lastStereoSample = firstStereoSample + stereoSampleCount;

	//i32 currentStereoSample = ModuleReplaySetSamplePos(replay, firstStereoSample);
	i32 currentStereoSample = replay_seek(replay, firstStereoSample);
	ASSERT(currentStereoSample <= firstStereoSample);

	LOG(Info, "SetPos(%d) vs. WantPos(%u)\n", currentStereoSample, firstStereoSample);

	i16 *dstSamples = (i16*)samples;

	while (currentStereoSample < lastStereoSample)
	{
		i32 *srcSamples = mixedSamples;
		i32 renderedStereoSampleCount = replay_get_audio(replay, srcSamples, 0 );
		LOG(Info, "- Rendered %u stereo samples\n", renderedStereoSampleCount);

		for (u32 i = 0; i < renderedStereoSampleCount && currentStereoSample < lastStereoSample; ++i)
		{
			if ( currentStereoSample >= firstStereoSample && currentStereoSample < lastStereoSample )
			{
				*dstSamples++ = ClipI32ToI16( *srcSamples++ );
				*dstSamples++ = ClipI32ToI16( *srcSamples++ );
			}
			++currentStereoSample;
		}
	}
}

// returns the number of mono samples loaded
u32 LoadSamplesFromModFile(struct replay *replay, i16 *ring, u32 ringMask, u32 writeIndex)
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

		u32 writeIndex = audio.musicBufferWriteSampleIndex;

		while ( GetSecondsElapsed(beginClock, GetClock()) < budgetSeconds )
		{
			const u32 readIndex = audio.musicBufferReadSampleIndex;
			const u32 writtenSampleCount = writeIndex - readIndex;
			ASSERT(writtenSampleCount <= audio.musicBufferSampleCount);

			const u32 freeSampleCount = audio.musicBufferSampleCount - writtenSampleCount;
			if ( writtenSampleCount >= maxAheadSampleCount || freeSampleCount < maxTickSampleCount )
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

void RenderAudio(Engine &engine, AudioBuffer &audioBuffer)
{
	Audio &audio = engine.audio;

	if (!audio.initialized) {
		return;
	}

	if ( audioBuffer.frameCount == 0 ) {
		return;
	}

	AudioCmdQueue_Process(audio);

	Scratch scratch;

	f32 *realSamples = PushArray(scratch.arena, f32, audioBuffer.frameCount * 2.0f );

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
		const u32 availableMusicSampleCount = writeIndex - readIndex;
		const u32 musicSampleCount = Min(audioBuffer.frameCount * 2, availableMusicSampleCount);
		f32 *dstSample = realSamples;
		for (u32 i = 0; i < musicSampleCount; ++i)
		{
			*dstSample++ = (f32)audio.musicBuffer[(readIndex + i) & mask];
		}

		FullReadBarrier();

		audio.musicBufferReadSampleIndex = readIndex + musicSampleCount;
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
							FileSeek(engine.package.file, sourceClip.packageOffset + firstSampleIndex * sizeof(i16));
							ReadFromFile(engine.package.file, chunk->samples, chunkSampleCount * sizeof(i16));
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

			FullWriteBarrier();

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
		audio.module = nullptr;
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
			} else if ( !FileSeek(engine.package.file, musicFile.location.offset) || !ReadFromFile(engine.package.file, bytes, musicFile.location.size) ) {
				LOG(Warning, "Could not read music file %s from the package\n", musicFile.name);
			} else {
				chunk.bytes = bytes;
				chunk.size = musicFile.location.size;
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
					audio.module = module;
					audio.moduleReplay = replay;
					audio.musicFile = musicId;
					audio.moduleSampleCount = replay_calculate_duration( audio.moduleReplay ) * 2;
				}
				else
				{
					LOG(Warning, "Could not create music file replay\n");
					ResetArena(audio.moduleArena);
					audio.module = nullptr;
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

