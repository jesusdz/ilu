#ifndef STRGEN_H
#define STRGEN_H

#define MAX_STRINGS 4096

static bool IsKeyStart(char c)
{
	return ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || c == '_';
}

static bool IsKeyChar(char c)
{
	return IsKeyStart(c) || ( c >= '0' && c <= '9' );
}

static bool ParseStrings(const char *filename, const char *text, String *keys, String *strings, u32 &stringCount)
{
	const char *ptr = text;
	u32 line = 1;
	stringCount = 0;

	// UTF-8 byte order mark, which Windows editors (Notepad) may write at the start of the file
	if ( (byte)ptr[0] == 0xEF && (byte)ptr[1] == 0xBB && (byte)ptr[2] == 0xBF ) {
		ptr += 3;
	}

	while ( *ptr )
	{
		const char c = *ptr;

		if ( c == '\n' ) {
			line++;
			ptr++;
		} else if ( c == ' ' || c == '\t' || c == '\r' ) {
			ptr++;
		} else if ( c == '/' && ptr[1] == '/' ) {
			while ( *ptr && *ptr != '\n' ) {
				ptr++;
			}
		} else if ( IsKeyStart(c) ) {
			const char *keyStart = ptr;
			while ( IsKeyChar(*ptr) ) {
				ptr++;
			}
			const String key = MakeString(keyStart, (u32)(ptr - keyStart));

			while ( *ptr == ' ' || *ptr == '\t' ) {
				ptr++;
			}
			if ( *ptr != '"' )
			{
				LOG(Error, "%s(%u): expected a quoted string after key %.*s\n", filename, line, (int)key.size, key.str);
				return false;
			}
			ptr++;
			const char *textStart = ptr;
			while ( *ptr != '"' )
			{
				if ( *ptr == 0 || *ptr == '\n' )
				{
					LOG(Error, "%s(%u): unterminated string for key %.*s\n", filename, line, (int)key.size, key.str);
					return false;
				}
				if ( *ptr == '\\' )
				{
					const char escaped = ptr[1];
					if ( escaped != '"' && escaped != '\\' && escaped != 'n' )
					{
						LOG(Error, "%s(%u): invalid escape in key %.*s, only \\\" \\\\ and \\n are supported\n", filename, line, (int)key.size, key.str);
						return false;
					}
					ptr += 2;
				}
				else
				{
					ptr++;
				}
			}
			const String text = MakeString(textStart, (u32)(ptr - textStart));
			ptr++;

			for (u32 i = 0; i < stringCount; ++i)
			{
				if ( StrEq(keys[i], key) )
				{
					LOG(Error, "%s(%u): duplicate key %.*s\n", filename, line, (int)key.size, key.str);
					return false;
				}
			}
			if ( stringCount == MAX_STRINGS )
			{
				LOG(Error, "%s(%u): more than %u keys\n", filename, line, MAX_STRINGS);
				return false;
			}
			keys[stringCount] = key;
			strings[stringCount] = text;
			stringCount++;
		} else {
			LOG(Error, "%s(%u): unexpected character '%c'\n", filename, line, c);
			return false;
		}
	}

	return true;
}

// The strings ParseStrings returns still hold their escapes, which it has validated.
// Writes text.size + 1 bytes at most, terminator included, and returns the unescaped length.
static u32 UnescapeString(String text, char *dst)
{
	u32 length = 0;
	for (u32 i = 0; i < text.size; ++i)
	{
		char c = text.str[i];
		if ( c == '\\' )
		{
			i++;
			c = text.str[i] == 'n' ? '\n' : text.str[i];
		}
		dst[length++] = c;
	}
	dst[length] = 0;
	return length;
}

#endif // STRGEN_H
