
static FilePath StringsFileName(Language lang)
{
	FilePath filename;
	SPrintf(filename.str, STRINGS_FILENAME_FORMAT, LanguageSuffix[lang]);
	return filename;
}

static bool FillEmptyStrings(Localization &loc, Language lang)
{
	const FilePath filename = StringsFileName(lang);

	Scratch scratch;
	const DataChunk *chunk = LoadRawFile(GetEngine(), scratch.arena, filename.str);
	if ( !chunk )
	{
		LOG(Warning, "Could not open strings file %s\n", filename.str);
		return false;
	}

	String *keys = PushArray(scratch.arena, String, MAX_STRINGS);
	String *texts = PushArray(scratch.arena, String, MAX_STRINGS);
	u32 count = 0;
	if ( !ParseStrings(filename.str, chunk->chars, keys, texts, count) )
	{
		return false;
	}

	for (u32 i = 0; i < count; ++i)
	{
		u32 index = 0;
		while ( index < Str_Count && !StrEq(keys[i], StringIdNames[index]) ) {
			index++;
		}
		if ( index == Str_Count )
		{
			LOG(Warning, "%s: key %.*s is not in the StringId enum, rebuild to add it\n", filename.str, (int)keys[i].size, keys[i].str);
			continue;
		}
		if ( loc.strings[index] ) {
			continue;
		}

		char *text = PushArray(loc.arena, char, texts[i].size + 1);
		UnescapeString(texts[i], text);
		loc.strings[index] = text;
	}

	return true;
}

static void LogEmptyStrings(const Localization &loc, Language lang)
{
	const FilePath filename = StringsFileName(lang);
	for (u32 i = 1; i < Str_Count; ++i)
	{
		if ( !loc.strings[i] ) {
			LOG(Warning, "%s: missing key %s\n", filename.str, StringIdNames[i]);
		}
	}
}

static void LoadStrings(Localization &loc, Language lang)
{
	ResetArena(loc.arena);
	for (u32 i = 0; i < Str_Count; ++i) {
		loc.strings[i] = nullptr;
	}

	if ( lang != LanguageEnglish )
	{
		if ( FillEmptyStrings(loc, lang) ) {
			LogEmptyStrings(loc, lang);
		}
	}

	if ( FillEmptyStrings(loc, LanguageEnglish) ) {
		LogEmptyStrings(loc, LanguageEnglish);
	}

	for (u32 i = 0; i < Str_Count; ++i)
	{
		if ( !loc.strings[i] )
		{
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
	if (loc.needsReload || filesChanged)
	{
		LoadStrings(loc, loc.language);
		loc.needsReload = false;
	}
}

void LocalizationSetLanguage(Localization &loc, Language lang)
{
	if (lang != loc.language)
	{
		loc.language = lang;
		loc.needsReload = true;
	}
}

const char *LocalizedString(const Localization &loc, StringId id)
{
	const char *str = loc.strings[id];
	return str;
}

