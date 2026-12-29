
#include "libs/ibxm/ibxm.h"

////////////////////////////////////////////////////////////////////////
// Voices

#define INVALID_VOICE_INDEX U32_MAX

static u32 AllocateVoice(const Audio &audio)
{
	u32 oldestIndex = 0;

	for (u32 i = 0; i < ARRAY_COUNT(audio.voices); ++i)
	{
		if (audio.voices[i].state == AUDIO_STATE_IDLE)
		{
			return i;
		}
		else if ((i32)(audio.voices[i].handle - audio.voices[oldestIndex].handle) < 0)
		{
			oldestIndex = i;
		}
	}

	return oldestIndex;
}

static u32 FindVoice(const Audio &audio, u32 handle)
{
	if (handle != INVALID_VOICE_HANDLE)
	{
		for (u32 i = 0; i < ARRAY_COUNT(audio.voices); ++i)
		{
			if (audio.voices[i].handle == handle)
			{
				return i;
			}
		}
	}

	return INVALID_VOICE_INDEX;
}

////////////////////////////////////////////////////////////////////////
// Audio system init

// At 48000 Hz, 2 channels, 2 bytes per mono sample, 1MB is about 6 seconds of audio

#define AUDIO_CHUNK_MEMORY MB(4)
#define AUDIO_MODULE_MEMORY MB(2)
#define AUDIO_MUSIC_TICK_SAMPLE_COUNT (AUDIO_FRAMES_PER_SECOND/3) // One replay tick at the slowest tempo (32 BPM)

bool InitializeAudio(Audio &audio, Arena &globalArena)
{
	// Allocate audio chunks
	const u32 totalChunkCount = AUDIO_CHUNK_MEMORY / sizeof(AudioChunk);

	// Make sure we at least have as many audio chunks as simultaneous voices. Every sound
	// is split in a sequence of chunks, and a voice mixes one chunk at a time, right after
	// fetching it.
	if (totalChunkCount < MAX_VOICES)
	{
		LOG(Error, "- totalChunkCount (%u) must be >= MAX_VOICES (%u)\n", totalChunkCount, MAX_VOICES);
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

	// Voices
	audio.nextVoiceHandle = 1;

	// Allocate music mix buffer
	audio.musicTickSamples = PushArray(globalArena, i32, AUDIO_MUSIC_TICK_SAMPLE_COUNT);
	if ( audio.musicTickSamples == nullptr )
	{
		LOG(Error, "- Could not allocate the music mix buffer\n");
		return false;
	}
	audio.musicTickSampleCount = 0;
	audio.musicTickReadIndex = 0;

	// Mod track
	audio.musicArena = PushSubArena(globalArena, AUDIO_MODULE_MEMORY, "MOD arena");
	audio.musicReplay = nullptr;
	audio.musicState = AUDIO_STATE_IDLE;
	audio.requestedMusic = {};

	audio.masterVolume = 1.0f;
	audio.musicVolume = 1.0f;
	audio.soundVolume = 1.0f;

	audio.musicFade = 1.0f;
	audio.musicFadeTarget = 1.0f;
	audio.musicFadeStep = 0.0f;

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
#define WAVE_FRAME_SIZE (AUDIO_CHANNEL_COUNT * sizeof(i16))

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

static u32 WAVFrameSize(const WAVE_fmt &fmt)
{
	return fmt.NumChannels * fmt.BitsPerSample / 8u;
}

// Leaves the file at the first byte of the data chunk. Sizes near I32_MAX are refused: fseek
// takes a 32-bit long on Windows, and a skip that wraps negative could loop forever.
static bool WAVReadHeaders(FILE *file, const char *filename, WAVE_fmt &fmt, u32 &frameCount)
{
	u32 dataSize = 0;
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
			dataSize = chunk.Size;
			foundData = true;
		} else {
			LOG(Warning, "Sound file %s has its data chunk before its fmt chunk\n", filename);
			valid = false;
		}
	}

	if ( valid )
	{
		const bool validChannels = fmt.NumChannels == 1 || fmt.NumChannels == 2;
		const bool validBits = fmt.BitsPerSample == 8 || fmt.BitsPerSample == 16;
		if ( fmt.AudioFormat == WAVE_FORMAT_PCM && fmt.SampleRate == AUDIO_FRAMES_PER_SECOND && validChannels && validBits ) {
			frameCount = dataSize / WAVFrameSize(fmt);
		} else {
			LOG(Warning, "Sound file %s is format %u, %u Hz, %u channels, %u bits: only 8 or 16-bit PCM with 1 or 2 channels at %u Hz is supported\n",
				filename, (u32)fmt.AudioFormat, fmt.SampleRate, (u32)fmt.NumChannels, (u32)fmt.BitsPerSample, AUDIO_FRAMES_PER_SECOND);
			valid = false;
		}
	}

	return valid;
}

// Reads frames of any supported format as 16-bit stereo. The file's frames are never bigger than
// that, so they are read at the end of the buffer and converted in place from the start: the
// write index can never overtake the read index.
static bool WAVReadFrames(FILE *file, const WAVE_fmt &fmt, i16 *samples, u32 frameCount)
{
	const u64 srcSize = (u64)frameCount * WAVFrameSize(fmt);
	byte *src = (byte*)samples + (u64)frameCount * WAVE_FRAME_SIZE - srcSize;

	const bool ok = fread(src, srcSize, 1, file) == 1;
	if ( ok )
	{
		for (u32 i = 0; i < frameCount; ++i)
		{
			const u32 left = i * fmt.NumChannels;
			const u32 right = left + fmt.NumChannels - 1;

			i16 leftSample = 0;
			i16 rightSample = 0;
			if ( fmt.BitsPerSample == 8 ) {
				leftSample = (i16)((src[left] - 128) * 256);
				rightSample = (i16)((src[right] - 128) * 256);
			} else {
				leftSample = ((const i16*)src)[left];
				rightSample = ((const i16*)src)[right];
			}

			samples[2 * i] = leftSample;
			samples[2 * i + 1] = rightSample;
		}
	}

	return ok;
}

bool LoadSoundFromWAVFile(const char *filename, Arena &arena, Sound &sound, void **outSamples)
{
	bool ok = false;

	FILE *file = WAVOpen(filename);
	if ( file != nullptr )
	{
		WAVE_fmt fmt = {};
		u32 frameCount = 0;
		if ( WAVReadHeaders(file, filename, fmt, frameCount) )
		{
			const u64 dataSize = (u64)frameCount * WAVE_FRAME_SIZE;

			if ( outSamples == nullptr ) {
				ok = true;
			} else if ( dataSize <= arena.size - arena.used ) {
				void *data = PushSize(arena, (u32)dataSize);
				if ( WAVReadFrames(file, fmt, (i16*)data, frameCount) ) {
					*outSamples = data;
					ok = true;
				} else {
					LOG(Warning, "Sound file %s is truncated\n", filename);
				}
			} else {
				LOG(Warning, "Sound file %s does not fit in arena %s (%u bytes)\n", filename, arena.name, (u32)dataSize);
			}

			if ( ok ) {
				sound.filename = filename;
				sound.sampleSize = sizeof(i16);
				sound.samplingRate = AUDIO_FRAMES_PER_SECOND;
				sound.channelCount = AUDIO_CHANNEL_COUNT;
				sound.sampleCount = frameCount * AUDIO_CHANNEL_COUNT;
			}
		}

		fclose(file);
	}

	return ok;
}

static bool LoadSoundFromWAVFile(const char *filename, Sound &sound)
{
	Arena dummyArena = {};
	return LoadSoundFromWAVFile(filename, dummyArena, sound, nullptr);
}

static bool LoadSamplesFromWAVFile(const char *filename, void *samples, u32 firstSampleIndex, u32 sampleCount)
{
	bool ok = false;
	const u32 firstFrameIndex = firstSampleIndex / AUDIO_CHANNEL_COUNT;
	const u32 readFrameCount = sampleCount / AUDIO_CHANNEL_COUNT;

	FILE *file = WAVOpen(filename);
	if ( file != nullptr )
	{
		WAVE_fmt fmt = {};
		u32 frameCount = 0;
		if ( WAVReadHeaders(file, filename, fmt, frameCount) )
		{
			if ( (u64)firstFrameIndex + readFrameCount <= frameCount )
			{
				if ( fseek(file, (long)(firstFrameIndex * WAVFrameSize(fmt)), SEEK_CUR) == 0 )
				{
					if ( WAVReadFrames(file, fmt, (i16*)samples, readFrameCount) ) {
						ok = true;
					} else {
						LOG(Warning, "Sound file %s is truncated\n", filename);
					}
				} else {
					LOG(Warning, "Could not seek to sample %u in sound file %s\n", firstSampleIndex, filename);
				}
			} else {
				LOG(Warning, "Sound file %s changed since the sound was created\n", filename);
			}
		}

		fclose(file);
	}

	if ( !ok ) {
		MemSet(samples, sampleCount * (u32)sizeof(i16), 0);
	}

	return ok;
}


////////////////////////////////////////////////////////////////////////
// MOD file loading

static void MusicUnload(Audio &audio)
{
	audio.musicState = AUDIO_STATE_IDLE;
	audio.musicReplay = nullptr;
	audio.musicTickSampleCount = 0;
	audio.musicTickReadIndex = 0;
	ResetArena(audio.musicArena);
}

static void MusicLoad(Audio &audio, const MusicSource &source)
{
	MusicUnload(audio);

	DataChunk chunk = {};

	if ( source.fromPackage )
	{
		byte *bytes = PushArray(audio.musicArena, byte, source.packageSize);
		if ( bytes ) {
			const bool seeked = FileSeek(audio.packageFile, source.packageOffset);
			bool read = false;
			if ( seeked ) {
				read = ReadFromFile(audio.packageFile, bytes, source.packageSize);
			}
			if ( read ) {
				chunk.bytes = bytes;
				chunk.size = source.packageSize;
			} else {
				LOG(Warning, "Could not read music at package offset %u from the package\n", source.packageOffset);
			}
		} else {
			LOG(Warning, "Could not load music at package offset %u (not enough space in the MOD arena)\n", source.packageOffset);
		}
	}
	else
	{
		DataChunk *chunkPtr = PushFile( audio.musicArena, source.filepath.str );
		if ( chunkPtr ) {
			chunk = *chunkPtr;
		} else {
			LOG(Warning, "Could not read music file %s (missing, empty, unreadable or too big for the MOD arena)\n", source.filepath.str);
		}
	}

	if ( chunk.bytes )
	{
		char message[64];
		struct data data;
		data.buffer = (char*)chunk.bytes;
		data.length = chunk.size;
		struct module *module = module_load(&data, message, &audio.musicArena);

		if (module)
		{
			ASSERT(calculate_mix_buf_len(AUDIO_FRAMES_PER_SECOND) <= (i32)AUDIO_MUSIC_TICK_SAMPLE_COUNT);
			struct replay *replay = new_replay(module, AUDIO_FRAMES_PER_SECOND, 1, &audio.musicArena);

			if (replay)
			{
				audio.musicReplay = replay;
			}
			else
			{
				LOG(Warning, "Could not create music replay\n");
			}
		}
		else
		{
			LOG(Warning, "Could not load music: %s\n", message);
		}
	}

	if ( audio.musicReplay == nullptr )
	{
		ResetArena(audio.musicArena);
	}
}


////////////////////////////////////////////////////////////////////////
// Sound chunk cache

static void ClearSoundChunks(Audio &audio)
{
	for (AudioChunk *chunk = audio.audioChunkSentinel.next; chunk != &audio.audioChunkSentinel; chunk = chunk->next)
	{
		chunk->soundKey = 0;
	}
}

static void ClearSoundChunks(Audio &audio, u32 soundKey)
{
	for (AudioChunk *chunk = audio.audioChunkSentinel.next; chunk != &audio.audioChunkSentinel; chunk = chunk->next)
	{
		if ( chunk->soundKey == soundKey )
		{
			chunk->soundKey = 0;
		}
	}
}

static AudioChunk *GetSoundChunk(Audio &audio, const SoundSource &soundSource, u32 chunkIndex)
{
	const u32 firstSampleIndex = chunkIndex * AUDIO_CHUNK_SAMPLE_COUNT;

	// Search chunk
	AudioChunk *chunk = audio.audioChunkSentinel.next;
	AudioChunk *end = &audio.audioChunkSentinel;
	while (chunk != end)
	{
		if ( soundSource.soundKey == chunk->soundKey && chunkIndex == chunk->index ) {
			break;
		}
		chunk = chunk->next;
	}

	// No chunk found, get LRU and populate it
	if ( chunk == end )
	{
		chunk = audio.audioChunkSentinel.prev;
		chunk->soundKey = soundSource.soundKey;
		chunk->index = chunkIndex;

		const u32 chunkSampleCount = Min(AUDIO_CHUNK_SAMPLE_COUNT, soundSource.sampleCount - firstSampleIndex);
		if ( soundSource.fromPackage )
		{
			const bool seeked = FileSeek(audio.packageFile, soundSource.packageOffset + firstSampleIndex * sizeof(i16));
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
			LoadSamplesFromWAVFile(soundSource.filename.str, chunk->samples, firstSampleIndex, chunkSampleCount);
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

	return chunk;
}


////////////////////////////////////////////////////////////////////////
// Audio command queue

// False only when the queue is full and the command was dropped.
static bool AudioCmdQueue_Push(const AudioCmd &cmd)
{
	bool pushed = true;

	if ( GetHost().hasAudioOutput )
	{
		AudioCmdQueue &queue = GetEngine().audio.cmdQueue;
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
		case AudioCmd_SoundPlay: {
			const u32 voiceIndex = AllocateVoice(audio);
			audio.voices[voiceIndex].handle = cmd.voiceHandle;
			audio.voices[voiceIndex].sound = cmd.sound;
			audio.voices[voiceIndex].playSampleIndex = 0;
			audio.voices[voiceIndex].state = AUDIO_STATE_PLAYING;
			break;
		}
		case AudioCmd_SoundPause: {
			const u32 voiceIndex = FindVoice(audio, cmd.voiceHandle);
			if ( voiceIndex != INVALID_VOICE_INDEX ) {
				if ( audio.voices[voiceIndex].state == AUDIO_STATE_PLAYING ) {
					audio.voices[voiceIndex].state = AUDIO_STATE_PAUSED;
				}
			}
			break;
		}
		case AudioCmd_SoundResume: {
			const u32 voiceIndex = FindVoice(audio, cmd.voiceHandle);
			if ( voiceIndex != INVALID_VOICE_INDEX ) {
				if ( audio.voices[voiceIndex].state == AUDIO_STATE_PAUSED ) {
					audio.voices[voiceIndex].state = AUDIO_STATE_PLAYING;
				}
			}
			break;
		}
		case AudioCmd_SoundStop: {
			const u32 voiceIndex = FindVoice(audio, cmd.voiceHandle);
			if ( voiceIndex != INVALID_VOICE_INDEX ) {
				audio.voices[voiceIndex] = {};
			}
			break;
		}
		case AudioCmd_SoundStopVoices:
			for (u32 i = 0; i < ARRAY_COUNT(audio.voices); ++i) {
				if ( audio.voices[i].state != AUDIO_STATE_IDLE && audio.voices[i].sound.soundKey == cmd.soundKey ) {
					audio.voices[i] = {};
				}
			}
			ClearSoundChunks(audio, cmd.soundKey);
			break;
		case AudioCmd_MusicPlay:
			if (cmd.music.valid && (cmd.music.reload || !audio.musicReplay)) {
				MusicLoad(audio, cmd.music);
			}
			if (audio.musicReplay) {
				audio.musicState = AUDIO_STATE_PLAYING;
			}
			break;
		case AudioCmd_MusicPause:
			if (audio.musicState == AUDIO_STATE_PLAYING) {
				audio.musicState = AUDIO_STATE_PAUSED;
			}
			break;
		case AudioCmd_MusicStop:
			MusicUnload(audio);
			break;
		case AudioCmd_MusicFade:
			audio.musicFadeTarget = cmd.volume;
			if (cmd.fadeSeconds > 0.0f) {
				audio.musicFadeStep = (cmd.volume - audio.musicFade) / (cmd.fadeSeconds * AUDIO_FRAMES_PER_SECOND);
			} else {
				audio.musicFade = cmd.volume;
				audio.musicFadeStep = 0.0f;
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
		case AudioCmd_SetMasterVolume:
			audio.masterVolume = cmd.volume;
			break;
		case AudioCmd_SetMusicVolume:
			audio.musicVolume = cmd.volume;
			break;
		case AudioCmd_SetSoundVolume:
			audio.soundVolume = cmd.volume;
			break;
		case AudioCmd_StopAll:
			for (u32 i = 0; i < ARRAY_COUNT(audio.voices); ++i) {
				audio.voices[i] = {};
			}
			ClearSoundChunks(audio);
			break;
	}
}

static void AudioCmdQueue_Process(Audio &audio)
{
	AudioCmdQueue &queue = audio.cmdQueue;
	while (queue.readPos != queue.writePos)
	{
		FullReadBarrier();
		const AudioCmd &cmd = queue.slots[queue.readPos % AUDIO_CMD_QUEUE_CAPACITY];
		AudioCmdQueue_ProcessCommand(audio, cmd);
		FullReadBarrier();
		queue.readPos = queue.readPos + 1;
	}
}


////////////////////////////////////////////////////////////////////////
// Audio mixer

static f32 AdvanceMusicFade(Audio &audio)
{
	const f32 remaining = audio.musicFadeTarget - audio.musicFade;
	if ( Abs(remaining) <= Abs(audio.musicFadeStep) ) {
		audio.musicFade = audio.musicFadeTarget;
	} else {
		audio.musicFade += audio.musicFadeStep;
	}
	return audio.musicFade;
}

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

	const u32 outputSampleCount = audioBuffer.frameCount * AUDIO_CHANNEL_COUNT;
	f32 *realSamples = PushArray(scratch.arena, f32, outputSampleCount);

	// Clear audio buffer
	for (u32 i = 0; i < outputSampleCount; ++i)
	{
		realSamples[i] = 0.0f;
	}

	// Render music
	if ( audio.musicState == AUDIO_STATE_PLAYING && audio.musicReplay != nullptr )
	{
		// Mixes the playing track into samples, a replay tick at a time. A tick rarely matches the
		// callback length, so what is left of the last one is kept for the next callback.

		bool finished = false;
		u32 mixedCount = 0;

		while ( !finished && mixedCount < outputSampleCount )
		{
			if ( audio.musicTickReadIndex == audio.musicTickSampleCount )
			{
				const i32 frameCount = replay_get_audio(audio.musicReplay, audio.musicTickSamples, 0);
				audio.musicTickSampleCount = (u32)frameCount * AUDIO_CHANNEL_COUNT;
				audio.musicTickReadIndex = 0;
				ASSERT(audio.musicTickSampleCount <= AUDIO_MUSIC_TICK_SAMPLE_COUNT);
			}

			const u32 remainingSampleCount = audio.musicTickSampleCount - audio.musicTickReadIndex;
			const u32 count = Min(remainingSampleCount, outputSampleCount - mixedCount);

			const i32 *src = audio.musicTickSamples + audio.musicTickReadIndex;
			f32 *dst = realSamples + mixedCount;
			for (u32 i = 0; i < count; i += AUDIO_CHANNEL_COUNT)
			{
				const f32 gain = audio.musicVolume * AdvanceMusicFade(audio);
				for (u32 channel = 0; channel < AUDIO_CHANNEL_COUNT; ++channel)
				{
					dst[i + channel] += (f32)ClipI32ToI16(src[i]) * gain;
				}
			}

			audio.musicTickReadIndex += count;
			mixedCount += count;
			finished = remainingSampleCount == 0;
		}
	}
	else
	{
		audio.musicFade = audio.musicFadeTarget;
	}

	// Render sounds
	for (u32 voiceIndex = 0; voiceIndex < ARRAY_COUNT(audio.voices); ++voiceIndex)
	{
		Voice &voice = audio.voices[voiceIndex];

		if ( voice.state == AUDIO_STATE_PLAYING )
		{
			const SoundSource &soundSource = voice.sound;
			bool finished = soundSource.sampleCount == 0;
			u32 mixedCount = 0;

			while ( !finished && mixedCount < outputSampleCount )
			{
				const u32 chunkIndex = voice.playSampleIndex / AUDIO_CHUNK_SAMPLE_COUNT;
				const u32 firstSampleIndex = chunkIndex * AUDIO_CHUNK_SAMPLE_COUNT;
				const AudioChunk *chunk = GetSoundChunk(audio, soundSource, chunkIndex);

				const u32 remainingSoundSampleCount = soundSource.sampleCount - voice.playSampleIndex;
				const u32 remainingChunkSampleCount = firstSampleIndex + AUDIO_CHUNK_SAMPLE_COUNT - voice.playSampleIndex;
				const u32 remainingSampleCount = Min(remainingSoundSampleCount, remainingChunkSampleCount);
				const u32 count = Min(remainingSampleCount, outputSampleCount - mixedCount);

				// Copy requested samples from chunk to real samples
				const i16 *src = chunk->samples + (voice.playSampleIndex - firstSampleIndex);
				f32 *dst = realSamples + mixedCount;
				const f32 gain = audio.soundVolume;
				for (u32 i = 0; i < count; ++i)
				{
					dst[i] += (f32)src[i] * gain;
				}

				voice.playSampleIndex += count;
				mixedCount += count;
				finished = voice.playSampleIndex >= soundSource.sampleCount;
			}

			if ( finished )
			{
				voice = {};
			}
		}
	}

	// Convert f32 samples back to i16 samples
	for (u32 i = 0; i < outputSampleCount; ++i)
	{
		audioBuffer.samples[i] = (i16)Clamp(audio.masterVolume * realSamples[i], -32768.0f, 32767.0f);
	}
}


////////////////////////////////////////////////////////////////////////
// Sound and voice management

Sound &GetSound(ID id)
{
	ASSERT( Valid(id) );
	Sound &sound = *((Sound*)GetObject(id));
	return sound;
}

// Appends a sound and gives it its ID. Null when the array is full.
static Sound *PushSound(Audio &audio, const Sound &desc)
{
	if ( audio.soundCount == MAX_SOUNDS )
	{
		LOG(Warning, "Could not create sound, the sound array is full.\n");
		return nullptr;
	}

	Sound &sound = audio.sounds[audio.soundCount++];
	sound = desc;

	BindID(&sound.id, &sound, ReflexID_Sound);

	return &sound;
}

ID CreateSound(Audio &audio, const Sound &soundDesc)
{
	Sound *sound = PushSound(audio, soundDesc);
	if ( !sound ) {
		LOG(Warning, "Could not load sound %s (no more space left for sounds)\n", soundDesc.name);
		return {};
	}

	if ( IsAssetFromFile(soundDesc.flags) && !LoadSoundFromWAVFile(soundDesc.filename, *sound) )
	{
		LOG(Warning, "Could not load sound file %s\n", soundDesc.filename);
		RemoveSound(sound->id);
		return {};
	}

	return sound->id;
}

ID GetOrCreateSound(Audio &audio, const Sound &desc)
{
	ID id = {};
	for (u32 i = 0; i < audio.soundCount; ++i)
	{
		const Sound &soundDesc = audio.sounds[i];
		if ( !( desc.flags & AssetFlag_DontSave ) && StrEq(desc.name, soundDesc.name)) {
			id = soundDesc.id;
			break;
		}
	}

	if ( !id )
	{
		id = CreateSound(audio, desc);
	}
	return id;
}

void RemoveSound(ID id)
{
	if (id)
	{
		StopSoundVoices(id);
		GetSound(id).id = {};
		Invalidate(id);
	}
}

void CompactAudio(Audio &audio)
{
	COMPACT_ARRAY_BY_ID(Sound, audio.sounds, audio.soundCount, id, nullptr, nullptr, nullptr);

	COMPACT_ARRAY_BY_ID(Music, audio.musics, audio.musicCount, id, nullptr, nullptr, nullptr);
}

u32 PlaySound(Audio &audio, ID soundId)
{
	u32 handle = INVALID_VOICE_HANDLE;

	if (soundId)
	{
		if (audio.nextVoiceHandle == INVALID_VOICE_HANDLE) {
			audio.nextVoiceHandle++;
		}
		handle = audio.nextVoiceHandle++;

		const Sound &sound = GetSound(soundId);

		AudioCmd cmd = { .type = AudioCmd_SoundPlay, .voiceHandle = handle };
		cmd.sound.soundKey = soundId.slot;
		cmd.sound.sampleCount = sound.sampleCount;
		cmd.sound.packageOffset = sound.location.offset;
		cmd.sound.fromPackage = IsAssetFromPackage(sound.flags);
		if ( sound.filename ) {
			StrCopyN(cmd.sound.filename.str, sound.filename, MAX_PATH_LENGTH - 1);
		}

		AudioCmdQueue_Push(cmd);
	}
	else
	{
		LOG(Warning, "Cannot play an invalid sound\n");
	}

	return handle;
}

void PauseSound(u32 handle)
{
	if ( handle != INVALID_VOICE_HANDLE )
	{
		AudioCmd cmd = { .type = AudioCmd_SoundPause, .voiceHandle = handle };
		AudioCmdQueue_Push(cmd);
	}
}

void ResumeSound(u32 handle)
{
	if ( handle != INVALID_VOICE_HANDLE )
	{
		AudioCmd cmd = { .type = AudioCmd_SoundResume, .voiceHandle = handle };
		AudioCmdQueue_Push(cmd);
	}
}

void StopSound(u32 handle)
{
	if ( handle != INVALID_VOICE_HANDLE )
	{
		AudioCmd cmd = { .type = AudioCmd_SoundStop, .voiceHandle = handle };
		AudioCmdQueue_Push(cmd);
	}
}

void StopSoundVoices(ID soundId)
{
	if ( soundId )
	{
		AudioCmd cmd = { .type = AudioCmd_SoundStopVoices };
		cmd.soundKey = soundId.slot; // Same key PlaySound gives the voice
		AudioCmdQueue_Push(cmd);
	}
}


////////////////////////////////////////////////////////////////////////
// MOD music tracks

Music &GetMusic(ID id)
{
	ASSERT( Valid(id) );
	Music &music = *((Music*)GetObject(id));
	return music;
}

// Appends a music asset and gives it its ID. Null when the array is full.
static Music *PushMusic(Audio &audio, const Music &desc)
{
	if ( audio.musicCount == MAX_MUSICS )
	{
		LOG(Warning, "Could not create music, the music array is full.\n");
		return nullptr;
	}

	Music &music = audio.musics[audio.musicCount++];
	music = desc;

	BindID(&music.id, &music, ReflexID_Music);

	return &music;
}

ID CreateMusic(Audio &audio, const Music &musicDesc)
{
	Music *music = PushMusic(audio, musicDesc);
	if ( !music ) {
		LOG(Warning, "Could not load music %s (no more space left for music)\n", musicDesc.name);
		return {};
	}

	return music->id;
}

ID GetOrCreateMusic(Audio &audio, const Music &desc)
{
	ID id = {};
	for (u32 i = 0; i < audio.musicCount; ++i)
	{
		const Music &musicDesc = audio.musics[i];
		if ( !( desc.flags & AssetFlag_DontSave ) && StrEq(desc.name, musicDesc.name)) {
			id = musicDesc.id;
			break;
		}
	}

	if ( !id )
	{
		id = CreateMusic(audio, desc);
	}
	return id;
}

void DestroyMusic(ID id)
{
	if ( id )
	{
		GetMusic(id).id = {};
		Invalidate(id);
	}
}

void MusicPlay(Audio &audio, ID musicId)
{
	// A null musicId sends a command without a source: the mixer resumes the loaded track, if any
	AudioCmd cmd = { .type = AudioCmd_MusicPlay };

	if ( musicId )
	{
		const Music &music = GetMusic(musicId);
		const bool fromPackage = !IsAssetFromFile(music.flags);

		cmd.music.fromPackage = fromPackage;
		if (fromPackage) {
			cmd.music.packageOffset = music.location.offset;
			cmd.music.packageSize = music.location.size;
		} else if (music.filename) {
			cmd.music.filepath = MakePath( AssetDir, music.filename );
		}
		cmd.music.valid = true;
		cmd.music.reload = musicId != audio.requestedMusic; // Same track: resume it, don't restart it
	}

	// Only a delivered command changes the track: if it were dropped, the next play of the
	// same ID would not ask for a reload and the mixer would resume the previous track.
	if ( AudioCmdQueue_Push(cmd) && musicId )
	{
		audio.requestedMusic = musicId;
	}
}

void MusicPause()
{
	const AudioCmd cmd = { .type = AudioCmd_MusicPause };
	AudioCmdQueue_Push(cmd);
}

void MusicStop(Audio &audio)
{
	audio.requestedMusic = {};
	const AudioCmd cmd = { .type = AudioCmd_MusicStop };
	AudioCmdQueue_Push(cmd);
}

void MusicFade(f32 volume, f32 seconds)
{
	volume = Clamp(volume, 0.0f, 1.0f);
	const AudioCmd cmd = { .type = AudioCmd_MusicFade, .fadeSeconds = seconds, .volume = volume };
	AudioCmdQueue_Push(cmd);
}

bool MusicIsPlaying(const Audio &audio)
{
	return audio.musicState == AUDIO_STATE_PLAYING;
}


////////////////////////////////////////////////////////////////////////
// General audio API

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

void AudioSetMasterVolume(f32 volume)
{
	volume = Clamp(volume, 0.0f, 1.0f);
	const AudioCmd cmd = { .type = AudioCmd_SetMasterVolume, .volume = volume };
	AudioCmdQueue_Push(cmd);
}

void AudioSetMusicVolume(f32 volume)
{
	volume = Clamp(volume, 0.0f, 1.0f);
	const AudioCmd cmd = { .type = AudioCmd_SetMusicVolume, .volume = volume };
	AudioCmdQueue_Push(cmd);
}

void AudioSetSoundVolume(f32 volume)
{
	volume = Clamp(volume, 0.0f, 1.0f);
	const AudioCmd cmd = { .type = AudioCmd_SetSoundVolume, .volume = volume };
	AudioCmdQueue_Push(cmd);
}

void AudioStopAll(Audio &audio)
{
	MusicStop(audio);
	MusicFade(1.0f, 0.0f);

	const AudioCmd cmd = { .type = AudioCmd_StopAll };
	AudioCmdQueue_Push(cmd);
}
