
void LoadStrings(Localization &loc, Language lang)
{
	ResetArena(loc.arena);
	for (u32 i = 0; i < Str_Count; ++i) {
		loc.strings[i] = nullptr;
	}

	const char *suffix = LanguageSuffix[lang];
	char filename[64];
	SPrintf(filename, "strings_%s.txt", suffix);
	const FilePath filepath = MakePath(AssetDir, filename);

	Scratch scratch;
	const DataChunk *chunk = PushFile(scratch.arena, filepath.str);
	if ( !chunk )
	{
		LOG(Warning, "Could not open strings file %s\n", filepath.str);
	}
	else
	{
		String *keys = PushArray(scratch.arena, String, MAX_STRINGS);
		String *texts = PushArray(scratch.arena, String, MAX_STRINGS);
		u32 count = 0;
		if ( ParseStrings(filepath.str, chunk->chars, keys, texts, count) )
		{
			for (u32 i = 0; i < count; ++i)
			{
				u32 index = 0;
				while ( index < Str_Count && !StrEq(keys[i], StringIdNames[index]) ) {
					index++;
				}
				if ( index == Str_Count )
				{
					LOG(Warning, "%s: key %.*s is not in the StringId enum, rebuild to add it\n", filepath.str, (int)keys[i].size, keys[i].str);
					continue;
				}

				char *text = PushArray(loc.arena, char, texts[i].size + 1);
				UnescapeString(texts[i], text);
				loc.strings[index] = text;
			}
		}
	}

	for (u32 i = 0; i < Str_Count; ++i)
	{
		if ( !loc.strings[i] )
		{
			if ( chunk ) {
				LOG(Warning, "%s: missing key %s\n", filepath.str, StringIdNames[i]);
			}

			const char *name = StringIdNames[i];
			char *text = PushArray(loc.arena, char, StrLen(name) + 3);
			SPrintf(text, "[%s]", name);
			loc.strings[i] = text;
		}
	}
}

void LocalizationApplyChanges(Engine &engine, const Host &host)
{
	Localization &loc = engine.localization;
	const bool filesChanged = engine.settings.hotReload && host.fileChangesDetected;
	if (loc.nextLanguage != loc.language || filesChanged)
	{
		loc.language = loc.nextLanguage;
		LoadStrings(loc, loc.language);
	}
}

void LocalizationSetLanguage(Localization &loc, Language lang, bool forceReload)
{
	loc.nextLanguage = lang;
	loc.language = LanguageCount;
}

const char *LocalizedString(const Localization &loc, StringId id)
{
	const char *str = loc.strings[id];
	return str;
}

