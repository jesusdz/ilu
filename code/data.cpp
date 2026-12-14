
static u32 U32FromChars(char a, char b, char c, char d)
{
	const u32 res =
		(u32)a << 0 |
		(u32)b << 8 |
		(u32)c << 16 |
		(u32)d << 24 ;
	return res;
}

#if USE_DATA_BUILD

////////////////////////////////////////////////////////////////////////
// Shader compilation

static FilePath GetShaderHlslFilePath(u32 index)
{
	FilePath filepath;
	const ShaderSourceDesc &desc = shaderSourceDescs[index];
	SPrintf(filepath.str, "%s/code/shaders/%s", ProjectDir, desc.filename);
	return filepath;
}

static FilePath GetShaderSpirvFilePath(u32 index)
{
	FilePath filepath;
	const ShaderSourceDesc &desc = shaderSourceDescs[index];
	SPrintf(filepath.str, "%s/shaders/%s.spv", DataDir, desc.name);
	return filepath;
}

static FilePath GetShaderDisasmFilePath(u32 index)
{
	FilePath filepath;
	const ShaderSourceDesc &desc = shaderSourceDescs[index];
	SPrintf(filepath.str, "%s/shaders/%s.dis", DataDir, desc.name);
	return filepath;
}

void CompileShader(u32 index)
{
	ASSERT(index < ARRAY_COUNT(shaderSourceDescs));
	const ShaderSourceDesc &desc = shaderSourceDescs[index];

#if PLATFORM_WINDOWS
	constexpr const char *dxc = "dxc/windows/bin/x64/dxc.exe";
#elif PLATFORM_LINUX
	constexpr const char *dxc = "dxc/linux/bin/dxc";
#elif PLATFORM_MACOS
	constexpr const char *dxc = "dxc/macos/bin/dxc";
#else
	constexpr const char *dxc = "<none>";
#endif
	constexpr const char *flags = "-spirv -O3";

	const char *target =
		desc.type == ShaderTypeVertex ? "vs_6_7" :
		desc.type == ShaderTypeFragment ? "ps_6_7" :
		desc.type == ShaderTypeCompute ? "cs_6_7" :
		"unknown";
	const char *entry = desc.entryPoint;
	const char *defines = desc.defines ? desc.defines : "";

	const FilePath filepathSpirv = GetShaderSpirvFilePath(index);
	const FilePath filepathDisasm = GetShaderDisasmFilePath(index);
	const FilePath filepathHlsl = GetShaderHlslFilePath(index);

	char commandline[MAX_PATH_LENGTH];
	SPrintf(commandline,
			"%s/%s "
			"%s -T %s -E %s "
			"%s "
			"-Fo %s -Fc %s "
			"%s",
			ProjectDir, dxc,
			flags, target, entry,
			defines,
			filepathSpirv.str, filepathDisasm.str,
			filepathHlsl.str);
	LOG(Info, "%s\n", commandline);
	ExecuteProcess(commandline);
}

void CompileShaders()
{
	CreateDirectory( MakePath(ProjectDir, "build").str );
	CreateDirectory( MakePath(ProjectDir, "build/shaders").str );

	for (u32 i = 0; i < ARRAY_COUNT(shaderSourceDescs); ++i)
	{
		CompileShader(i);
	}
}

bool CompileModifiedShaders()
{
	bool recompiled = false;

	for (u32 i = 0; i < ARRAY_COUNT(shaderSourceDescs); ++i)
	{
		const FilePath filepathHlsl = GetShaderHlslFilePath(i);
		const FilePath filepathSpirv = GetShaderSpirvFilePath(i);

		u64 timestampHlsl = 0;
		u64 timestampSpirv = 0;
		const bool success1 = GetFileLastWriteTimestamp(filepathHlsl.str, timestampHlsl);
		const bool success2 = GetFileLastWriteTimestamp(filepathSpirv.str, timestampSpirv);
		const bool someError = !success1 || !success2;

		// In case of error recovering the timestamp, we compile just in case
		if (someError || timestampHlsl > timestampSpirv)
		{
			CompileShader(i);
			recompiled = true;
		}
	}

	return recompiled;
}










////////////////////////////////////////////////////////////////////////
// Raw files

static void AddShaders(AssetDescriptors &descs)
{
	descs.shaderDescs = GetShaderSourceDescs();
	descs.shaderDescCount = GetShaderSourceDescCount();
}

static void AddStringsRawFiles(AssetDescriptors &descs, Arena &arena)
{
	descs.rawFileNames = PushArray(arena, const char *, LanguageCount);
	descs.rawFileCount = LanguageCount;

	for (u32 lang = 0; lang < LanguageCount; ++lang)
	{
		char filename[64];
		SPrintf(filename, STRINGS_FILENAME_FORMAT, LanguageSuffix[lang]);
		descs.rawFileNames[lang] = PushString(arena, filename);
	}
}


static void AddDefaultFont(AssetDescriptors &descs, Arena &arena)
{
	if ( descs.fontDescCount == 0 )
	{
		// Packed without the builtin ID: loaded back, it is an ordinary scene font with a new ID
		// rather than a second object claiming the live builtin's slot
		Font desc = DefaultFontDesc();
		desc.id = {};

		descs.fontDescs = PushArray(arena, Font, 1);
		descs.fontDescs[0] = desc;
		descs.fontDescCount = 1;
	}
}


////////////////////////////////////////////////////////////////////////
// Text output

struct WriteContext
{
	Arena arena;
	char line[MAX_PATH_LENGTH];
	u32 indent;
};

static void WriteIndentation(WriteContext &ctx)
{
	for (u32 i = 0; i < ctx.indent; ++i) {
		PushChar(ctx.arena, ' ');
	}
}

static void NewLine(WriteContext &ctx)
{
	PushChar(ctx.arena, '\n');
}

static void WriteSectionLine(WriteContext &ctx, const char *name)
{
	constexpr u32 maxLineLength = 72;
	u32 lineLength = 0;

	NewLine(ctx);

	WriteIndentation(ctx);
	lineLength += ctx.indent;

	PushChar(ctx.arena, '/'); lineLength++;
	PushChar(ctx.arena, '/'); lineLength++;
	PushChar(ctx.arena, ' '); lineLength++;

	while (*name) {
		PushChar(ctx.arena, *name++);
		lineLength++;
	}

	PushChar(ctx.arena, ' '); lineLength++;

	while (lineLength < maxLineLength) {
		PushChar(ctx.arena, '/'); lineLength++;
	}

	NewLine(ctx);
	NewLine(ctx);
}

static void WriteLine(WriteContext &ctx, const char *format, ...)
{
	va_list vaList;
	va_start(vaList, format);

	// Push indentation
	WriteIndentation(ctx);

	// Push text
	const i32 len = VSPrintf(ctx.line, format, vaList);
	char *chars = (char*)PushSize(ctx.arena, len);
	MemCopy(chars, ctx.line, len);
	
	// Push new line
	NewLine(ctx);

	va_end(vaList);
}

// Neither indents nor ends the line, for pieces of one
static void WriteText(WriteContext &ctx, const char *format, ...)
{
	va_list vaList;
	va_start(vaList, format);

	const i32 len = VSPrintf(ctx.line, format, vaList);
	char *chars = (char*)PushSize(ctx.arena, len);
	MemCopy(chars, ctx.line, len);

	va_end(vaList);
}

static void PushIndent(WriteContext &ctx)
{
	ctx.indent++;
}

static void PopIndent(WriteContext &ctx)
{
	ASSERT(ctx.indent > 0);
	ctx.indent--;
}

static void WriteProperty(WriteContext &ctx, const ReflexMember &member, const void *field)
{
	WriteIndentation(ctx);
	WriteText(ctx, ".%s = ", member.name);
	member.ops->write(ctx, member, field);
	WriteText(ctx, ",");
	NewLine(ctx);
}

// Writes every property in `properties`, matched against `type`'s members by name
static void WritePropertyDescArray(WriteContext &ctx, const ReflexStruct &type, const PropertyDescArray &properties)
{
	for (u32 p = 0; p < properties.count; ++p)
	{
		const PropertyDesc &property = properties[p];
		const ReflexMember *member = FindProperty(type, property.name);
		if ( member && member->reflexId == property.type ) {
			WriteProperty(ctx, *member, property.value);
		} else {
			LOG(Warning, "<%s> has no property <%s> of its type anymore, it is not saved.\n", type.name, property.name);
		}
	}
}

static void WritePropertyDescArrayField(WriteContext &ctx, const char *fieldName, const ReflexStruct &type, const PropertyDescArray &properties)
{
	WriteLine(ctx, ".%s = {", fieldName);
	PushIndent(ctx);
	WritePropertyDescArray(ctx, type, properties);
	PopIndent(ctx);
	WriteLine(ctx, "},");
}

// A declaration writes its name as its identifier, so only nested structs ask for it as a field
static void WriteStruct(WriteContext &ctx, const ReflexStruct &type, const void *base, bool writeName = false)
{
	for (u32 i = 0; i < type.memberCount; ++i)
	{
		const ReflexMember &member = type.members[i];
		if ( !writeName && StrEq(member.name, "name") ) { continue; }
		if ( member.meta.flags & ReflexMetaFlag_Bin ) { continue; }
		WriteProperty(ctx, member, ReflexGetMemberPtr(base, &member));
	}
}

static void WriteComponentDesc(WriteContext &ctx, const ComponentDesc &desc)
{
	if ( desc.type == ComponentType_Script )
	{
		WriteLine(ctx, ".script = {");
		PushIndent(ctx);

		WriteLine(ctx, ".name = \"%s\",", desc.scriptName);

		const ReflexStruct *type = ReflexGetStructFromName(desc.scriptName);
		if ( desc.properties.count > 0 && !type ) {
			LOG(Warning, "Script <%s> is not reflected, its properties are not saved.\n", desc.scriptName);
		}

		if ( desc.properties.count > 0 && type )
		{
			WritePropertyDescArrayField(ctx, "properties", *type, desc.properties);
		}

		PopIndent(ctx);
		WriteLine(ctx, "},");
	}
	else
	{
		const ReflexStruct *type = ComponentReflexStruct(desc.type);
		if ( !type ) {
			LOG(Warning, "Component <%s> has no reflected descriptor, it is not saved.\n", ComponentNames[desc.type]);
			return;
		}

		WritePropertyDescArrayField(ctx, ComponentFieldNames[desc.type], *type, desc.properties);
	}
}

static void WriteEntityDescBody(WriteContext &ctx, const EntityDesc &desc, bool writeName)
{
	WriteStruct(ctx, *ReflexGetStruct(ReflexID_EntityDesc), &desc, writeName);

	for (u32 i = 0; i < desc.components.count; ++i)
	{
		WriteComponentDesc(ctx, desc.components[i]);
	}
}

void SaveAssetDescriptors(const char *path, const AssetDescriptors &assets)
{
	Scratch scratch(MB(16)); // room tile lists can make the text large
	WriteContext ctx = {
		.arena = scratch.arena,
	};

	LOG(Info, "Saving data to text file: %s\n", path);

	WriteSectionLine(ctx, "Scene");

	WriteLine(ctx, "Scene scene = {");

	PushIndent(ctx);
	WriteStruct(ctx, *ReflexGetStruct(ReflexID_SceneDesc), &assets.sceneDesc);
	PopIndent(ctx);

	WriteLine(ctx, "};");
	NewLine(ctx);

	WriteSectionLine(ctx, "Textures");

	for (u32 i = 0; i < assets.textureDescCount; ++i)
	{
		const Texture &desc = assets.textureDescs[i];

		WriteLine(ctx, "Texture %s = {", desc.name);

		PushIndent(ctx);
		WriteStruct(ctx, *ReflexGetStruct(ReflexID_Texture), &desc);
		PopIndent(ctx);

		WriteLine(ctx, "};");
		NewLine(ctx);
	}

	WriteSectionLine(ctx, "Fonts");

	for (u32 i = 0; i < assets.fontDescCount; ++i)
	{
		const Font &desc = assets.fontDescs[i];

		WriteLine(ctx, "Font %s = {", desc.name);

		PushIndent(ctx);
		WriteStruct(ctx, *ReflexGetStruct(ReflexID_Font), &desc);
		PopIndent(ctx);

		WriteLine(ctx, "};");
		NewLine(ctx);
	}

	WriteSectionLine(ctx, "Sprites");

	for (u32 i = 0; i < assets.spriteDescCount; ++i)
	{
		const Sprite &desc = assets.spriteDescs[i];

		WriteLine(ctx, "Sprite %s = {", desc.name);

		PushIndent(ctx);
		WriteStruct(ctx, *ReflexGetStruct(ReflexID_Sprite), &desc);
		PopIndent(ctx);

		WriteLine(ctx, "};");
		NewLine(ctx);
	}

	WriteSectionLine(ctx, "Materials");

	for (u32 i = 0; i < assets.materialDescCount; ++i)
	{
		const Material &desc = assets.materialDescs[i];

		WriteLine(ctx, "Material %s = {", desc.name);

		PushIndent(ctx);
		WriteStruct(ctx, *ReflexGetStruct(ReflexID_Material), &desc);
		PopIndent(ctx);

		WriteLine(ctx, "};");
		NewLine(ctx);
	}

	WriteSectionLine(ctx, "ParticleEffects");

	for (u32 i = 0; i < assets.particleEffectDescCount; ++i)
	{
		const ParticleEffect &desc = assets.particleEffectDescs[i];

		WriteLine(ctx, "ParticleEffect %s = {", desc.name);

		PushIndent(ctx);
		WriteStruct(ctx, *ReflexGetStruct(ReflexID_ParticleEffect), &desc);
		PopIndent(ctx);

		WriteLine(ctx, "};");
		NewLine(ctx);
	}

	WriteSectionLine(ctx, "Entities");

	for (u32 i = 0; i < assets.entityDescCount; ++i)
	{
		const EntityDesc &desc = assets.entityDescs[i];

		WriteLine(ctx, "Entity %s = {", desc.name);

		PushIndent(ctx);
		WriteEntityDescBody(ctx, desc, false);
		PopIndent(ctx);

		WriteLine(ctx, "};");
		NewLine(ctx);
	}

	WriteSectionLine(ctx, "Prefabs");

	for (u32 i = 0; i < assets.prefabDescCount; ++i)
	{
		const PrefabDesc &desc = assets.prefabDescs[i];

		WriteLine(ctx, "Prefab %s = {", desc.name);

		PushIndent(ctx);
		WriteStruct(ctx, *ReflexGetStruct(ReflexID_Prefab), &desc);
		WriteLine(ctx, ".entities = {");
		PushIndent(ctx);

		for (u32 e = 0; e < desc.entities.count; ++e)
		{
			const EntityDesc &entity = desc.entities[e];

			WriteLine(ctx, "{");
			PushIndent(ctx);
			WriteEntityDescBody(ctx, entity, true);
			PopIndent(ctx);
			WriteLine(ctx, "},");
		}

		PopIndent(ctx);
		WriteLine(ctx, "},");
		PopIndent(ctx);

		WriteLine(ctx, "};");
		NewLine(ctx);
	}

	WriteSectionLine(ctx, "Rooms");

	for (u32 i = 0; i < assets.roomDescCount; ++i)
	{
		const RoomDesc &desc = assets.roomDescs[i];

		WriteLine(ctx, "Room %s = {", desc.name);

		PushIndent(ctx);
		WriteStruct(ctx, *ReflexGetStruct(ReflexID_RoomDesc), &desc);
		WriteLine(ctx, ".layers = {");
		PushIndent(ctx);

		for (u32 l = 0; l < desc.layerCount; ++l)
		{
			const LayerDesc &layer = desc.layers[l];

			WriteLine(ctx, "{");
			PushIndent(ctx);
			WriteStruct(ctx, *ReflexGetStruct(ReflexID_LayerDesc), &layer, true);

			if (layer.tileCount > 0)
			{
				WriteLine(ctx, ".tiles = {");
				PushIndent(ctx);

				char tileLine[MAX_PATH_LENGTH];
				i32 tileLineLen = 0;
				u32 tilesInLine = 0;
				for (u32 t = 0; t < layer.tileCount; ++t)
				{
					const TileDesc &tile = layer.tiles[t];
					// Both union members are u32, so one raw view serializes either
					tileLineLen += SPrintf(tileLine + tileLineLen, "{%d, %d, %u}, ", tile.x, tile.y, tile.collider);
					if (++tilesInLine == 8 || t + 1 == layer.tileCount)
					{
						WriteLine(ctx, "%s", tileLine);
						tileLineLen = 0;
						tilesInLine = 0;
					}
				}

				PopIndent(ctx);
				WriteLine(ctx, "},");
			}

			PopIndent(ctx);
			WriteLine(ctx, "},");
		}

		PopIndent(ctx);
		WriteLine(ctx, "},");
		PopIndent(ctx);

		WriteLine(ctx, "};");
		NewLine(ctx);
	}

	WriteSectionLine(ctx, "Audio clips");

	for (u32 i = 0; i < assets.audioClipDescCount; ++i)
	{
		const AudioClip &desc = assets.audioClipDescs[i];

		WriteLine(ctx, "AudioClip %s = {", desc.name);

		PushIndent(ctx);
		WriteStruct(ctx, *ReflexGetStruct(ReflexID_AudioClip), &desc);
		PopIndent(ctx);

		WriteLine(ctx, "};");
		NewLine(ctx);
	}

	WriteSectionLine(ctx, "Music files");

	for (u32 i = 0; i < assets.musicFileDescCount; ++i)
	{
		const MusicFile &desc = assets.musicFileDescs[i];

		WriteLine(ctx, "MusicFile %s = {", desc.name);

		PushIndent(ctx);
		WriteStruct(ctx, *ReflexGetStruct(ReflexID_MusicFile), &desc);
		PopIndent(ctx);

		WriteLine(ctx, "};");
		NewLine(ctx);
	}

	if ( !WriteEntireFile(path, ctx.arena.base, ctx.arena.used) )
	{
		LOG(Warning, "Could not write data file: %s\n", path);
	}
}










////////////////////////////////////////////////////////////////////////
// Text scanner / parser

enum DTokenId
{
	// Single character tokens
	TOKEN_LEFT_BRACE,
	TOKEN_RIGHT_BRACE,
	TOKEN_COMMA,
	TOKEN_DOT,
	TOKEN_SEMICOLON,
	TOKEN_EQUAL,
	// Literals
	TOKEN_IDENTIFIER,
	TOKEN_STRING,
	TOKEN_CHARACTER,
	TOKEN_NUMBER,
	// End
	TOKEN_EOF,
	TOKEN_COUNT,
};

static const char *DTokenIdNames[] =
{
	// Single character tokens
	"TOKEN_LEFT_BRACE",
	"TOKEN_RIGHT_BRACE",
	"TOKEN_COMMA",
	"TOKEN_DOT",
	"TOKEN_SEMICOLON",
	"TOKEN_EQUAL",
	// Literals
	"TOKEN_IDENTIFIER",
	"TOKEN_STRING",
	"TOKEN_CHARACTER",
	"TOKEN_NUMBER",
	// End
	"TOKEN_EOF",
};

CT_ASSERT(ARRAY_COUNT(DTokenIdNames) == TOKEN_COUNT);

struct DToken
{
	DTokenId id;
	u32 line;
	String lexeme;
};

static DToken gNullToken = {
	.id = TOKEN_COUNT,
	.line = 0,
	.lexeme = { "", 0 },
};

struct DTokenList
{
	Arena *arena;
	DToken *tokens;
	i32 count;
	bool valid;
};

struct DScanner
{
	i32 start;
	i32 current;
	i32 currentInLine;
	u32 line;
	bool hasErrors;

	const char *text;
	u32 textSize;
};

static bool Char_IsEOL(char character)
{
	return character == '\n';
}

static bool Char_IsAlpha(char character)
{
	return
		( character >= 'a' && character <= 'z' ) ||
		( character >= 'A' && character <= 'Z' ) ||
		( character == '_' );
}

static bool Char_IsDigit(char character)
{
	return character >= '0' && character <= '9';
}

static bool Char_IsAlphaNumeric(char character)
{
	return Char_IsAlpha(character) || Char_IsDigit(character);
}

static bool DScanner_IsAtEnd(const DScanner &scanner)
{
	return scanner.current >= scanner.textSize;
}

static char DScanner_Advance(DScanner &scanner)
{
	ASSERT(scanner.current < scanner.textSize);
	char currentChar = scanner.text[scanner.current];
	scanner.current++;
	scanner.currentInLine++;
	return currentChar;
}

static bool DScanner_Consume(DScanner &scanner, char expected)
{
	if ( DScanner_IsAtEnd(scanner) ) return false;
	if ( scanner.text[scanner.current] != expected ) return false;
	scanner.current++;
	scanner.currentInLine++;
	return true;
}

static char DScanner_Peek(const DScanner &scanner)
{
	return DScanner_IsAtEnd(scanner) ? '\0' : scanner.text[ scanner.current ];
}

static char DScanner_PeekNext(const DScanner &scanner)
{
	if (scanner.current + 1 >= scanner.textSize) return '\0';
	return scanner.text[ scanner.current + 1 ];
}

static String DScanner_ScannedString(const DScanner &scanner)
{
	const char *lexemeStart = scanner.text + scanner.start;
	u32 lexemeSize = scanner.current - scanner.start;
	String scannedString = { lexemeStart, lexemeSize };
	return scannedString;
}

static void DScanner_AddToken(const DScanner &scanner, DTokenList &tokenList, DTokenId tokenId)
{
	DToken newToken = {};
	newToken.id = tokenId;
	newToken.lexeme = DScanner_ScannedString(scanner);
	newToken.line = scanner.line;

	PushStruct(*tokenList.arena, DToken);
	tokenList.tokens[tokenList.count++] = newToken;
}

static void DScanner_SetError(DScanner &scanner, const char *format, ...)
{
	va_list vaList;
	va_start(vaList, format);
	Printf("ERROR: %d:%d: ", scanner.line, scanner.currentInLine);
	VPrintf(format, vaList);
	Printf("\n");
	va_end(vaList);
	scanner.hasErrors = true;
}

static void DScanner_ScanToken(DScanner &scanner, DTokenList &tokenList)
{
	scanner.start = scanner.current;

	char c = DScanner_Advance(scanner);

	switch (c)
	{
		case '{': DScanner_AddToken(scanner, tokenList, TOKEN_LEFT_BRACE); break;
		case '}': DScanner_AddToken(scanner, tokenList, TOKEN_RIGHT_BRACE); break;
		case ',': DScanner_AddToken(scanner, tokenList, TOKEN_COMMA); break;
		case '.': DScanner_AddToken(scanner, tokenList, TOKEN_DOT); break;
		case ';': DScanner_AddToken(scanner, tokenList, TOKEN_SEMICOLON); break;
		case '=': DScanner_AddToken(scanner, tokenList, TOKEN_EQUAL ); break;
		case '/':
			if ( DScanner_Consume(scanner, '/') )
			{
				// Discard all chars until the end of line is reached
				while ( !Char_IsEOL( DScanner_Peek(scanner) ) && !DScanner_IsAtEnd(scanner) )
				{
					DScanner_Advance(scanner);
				}
			}
			else if ( DScanner_Consume(scanner, '*') )
			{
				bool closed = false;
				while ( !closed && !DScanner_IsAtEnd(scanner) )
				{
					const char commentChar = DScanner_Advance(scanner);
					if ( Char_IsEOL(commentChar) ) {
						scanner.line++;
						scanner.currentInLine = 0;
					}
						closed = commentChar == '*' && DScanner_Consume(scanner, '/');
				}

				if ( !closed )
				{
					DScanner_SetError( scanner, "Unterminated comment." );
					return;
				}
			}
			else
			{
				DScanner_SetError( scanner, "Unexpected character '/'." );
				return;
			}
			break;

		// Skip whitespaces
		case ' ':
		case '\r':
		case '\t':
			break;

		// End of line counter
		case '\n':
			scanner.line++;
			scanner.currentInLine = 0;
			break;

		case '\"':
			while ( DScanner_Peek(scanner) != '\"' && !DScanner_IsAtEnd(scanner) )
			{
				if ( Char_IsEOL( DScanner_Peek(scanner) ) ) {
					scanner.line++;
					scanner.currentInLine = 0;
				}
				DScanner_Advance(scanner);
			}

			if ( DScanner_IsAtEnd(scanner) )
			{
				DScanner_SetError( scanner, "Unterminated string." );
				return;
			}

			DScanner_Advance(scanner);

			DScanner_AddToken(scanner, tokenList, TOKEN_STRING);
			break;

		case '\'':
			{
				if ( DScanner_IsAtEnd(scanner) )
				{
					DScanner_SetError( scanner, "Unterminated character" );
					return;
				}
				char character = DScanner_Advance(scanner);
				if ( DScanner_Advance(scanner) != '\'' )
				{
					DScanner_SetError( scanner, "Invalid char literal '%c'", character);
					return;
				}
				DScanner_AddToken(scanner, tokenList, TOKEN_CHARACTER);
			}
			break;

		default:
			if ( Char_IsDigit(c) || ( c == '-' && Char_IsDigit( DScanner_Peek(scanner) ) ) )
			{
				while ( Char_IsDigit( DScanner_Peek(scanner) ) ) DScanner_Advance(scanner);

				if ( DScanner_Peek(scanner) == '.' && Char_IsDigit( DScanner_PeekNext(scanner) ) )
				{
					DScanner_Advance(scanner);
					while ( Char_IsDigit(DScanner_Peek(scanner)) ) DScanner_Advance(scanner);
					DScanner_Consume(scanner, 'f');
				}

				DScanner_AddToken(scanner, tokenList, TOKEN_NUMBER);
			}
			else if ( Char_IsAlpha(c) )
			{
				while ( Char_IsAlphaNumeric( DScanner_Peek(scanner) ) ) DScanner_Advance(scanner);

				DScanner_AddToken(scanner, tokenList, TOKEN_IDENTIFIER);
			}
			else
			{
				DScanner_SetError( scanner, "Unexpected character '%c'.", c );
			}
	}
}

static DTokenList DScan(Arena &arena, const char *text, u32 textSize)
{
	DTokenList tokenList = {};
	tokenList.arena = &arena;
	tokenList.tokens = (DToken*)(arena.base + arena.used);

	DScanner scanner = {};
	scanner.line = 1;
	scanner.hasErrors = false;
	scanner.text = text;
	scanner.textSize = textSize;

	while ( ! DScanner_IsAtEnd(scanner) )
	{
		DScanner_ScanToken(scanner, tokenList);
	}

	DScanner_AddToken(scanner, tokenList, TOKEN_EOF);
	tokenList.valid = !scanner.hasErrors;

	return tokenList;
}

struct DParser
{
	const DTokenList *tokenList;
	Arena *arena;
	u32 nextToken;
	u32 lastToken;
	bool hasErrors;
	bool hasFinished;
	AssetDescriptors *descriptors;
	PropertyDescPool propertyPool;
	ComponentDescPool componentPool;
	EntityDescPool entityPool;
};


static DParser DParser_Init(const DTokenList &tokenList, Arena &arena, AssetDescriptors &descriptors)
{
	const DParser parser = {
		.tokenList = &tokenList,
		.arena = &arena,
		.descriptors = &descriptors,
		.propertyPool = { .arena = &arena },
		.componentPool = { .arena = &arena },
		.entityPool = { .arena = &arena },
	};
	return parser;
}

static const DToken &DParser_GetPreviousToken( const DParser &parser )
{
	ASSERT(parser.nextToken > 0);
	return parser.tokenList->tokens[parser.nextToken-1];
}

static const DToken &DParser_GetNextToken( const DParser &parser )
{
	ASSERT(parser.nextToken < parser.tokenList->count);
	return parser.tokenList->tokens[parser.nextToken];
}

static bool DParser_HasFinished(const DParser &parser)
{
	const bool hasErrors = parser.hasErrors;
	const bool hasFinished = DParser_GetNextToken(parser).id == TOKEN_EOF;
	return hasErrors || hasFinished;
}

static bool DParser_IsNextToken( const DParser &parser, DTokenId tokenId )
{
	if ( DParser_HasFinished( parser ) ) {
		return tokenId == TOKEN_EOF;
	} else {
		ASSERT(parser.nextToken < parser.tokenList->count);
		return tokenId == parser.tokenList->tokens[parser.nextToken].id;
	}
}

static const DToken &DParser_GetLastToken( const DParser &parser )
{
	return parser.tokenList->tokens[parser.lastToken];
}

static void DParser_SetError(DParser &parser, const char *message)
{
	DToken token = DParser_GetNextToken(parser);
	LOG(Error, "DParser error: %d:%.*s %s\n", token.line, token.lexeme.size, token.lexeme.str, message);
	parser.hasErrors = true;
}

static const DToken &DParser_Consume( DParser &parser )
{
	if ( !DParser_HasFinished( parser ) ) {
		parser.nextToken++;
		parser.lastToken = parser.nextToken > parser.lastToken ? parser.nextToken : parser.lastToken;
		return DParser_GetPreviousToken(parser);
	} else {
		DParser_SetError(parser, "Reached end of file");
		return gNullToken;
	}
}

static bool DParser_TryConsume( DParser &parser, DTokenId tokenId )
{
	if ( DParser_IsNextToken( parser, tokenId ) ) {
		DParser_Consume( parser );
		return true;
	}
	return false;
}

static String DParser_ConsumeLexeme( DParser &parser )
{
	const DToken &token = DParser_Consume(parser);
	return token.lexeme;
}

static String DParser_ConsumeString( DParser &parser )
{
	const DToken &token = DParser_Consume(parser);
	String str = token.lexeme;
	str.str += 1; // Remove ""
	str.size -= 2; // Remove ""
	return str;
}

static f32 DParser_ConsumeF32( DParser &parser )
{
	const DToken &token = DParser_Consume(parser);
	const f32 res = StrToFloat(token.lexeme);
	return res;
}

static i32 DParser_ConsumeI32( DParser &parser )
{
	const DToken &token = DParser_Consume(parser);
	const i32 res = StrToInt(token.lexeme);
	return res;
}

static u32 DParser_ConsumeU32( DParser &parser )
{
	const DToken &token = DParser_Consume(parser);
	const u32 res = StrToUnsignedInt(token.lexeme);
	return res;
}

static ID DParser_ConsumeID( DParser &parser )
{
	ID id = { .slot = DParser_ConsumeU32(parser) };
	return id;
}

static void DParser_SkipFieldValue( DParser &parser )
{
	u32 depth = 0;

	while ( !DParser_HasFinished( parser ) )
	{
		const DTokenId next = DParser_GetNextToken(parser).id;

		if ( depth == 0 && ( next == TOKEN_COMMA || next == TOKEN_RIGHT_BRACE ) ) {
			break;
		}

		if ( next == TOKEN_LEFT_BRACE ) { depth++; }
		else if ( next == TOKEN_RIGHT_BRACE ) { depth--; }

		DParser_Consume(parser);
	}
}

static bool DParser_NextField( DParser &parser, String &field )
{
	DParser_TryConsume(parser, TOKEN_COMMA);

	if ( DParser_HasFinished(parser) || DParser_TryConsume(parser, TOKEN_RIGHT_BRACE) ) {
		return false;
	}

	DParser_TryConsume(parser, TOKEN_DOT);
	field = DParser_ConsumeLexeme(parser);
	DParser_TryConsume(parser, TOKEN_EQUAL);
	return true;
}

static uint2 DParser_ConsumeUint2( DParser &parser )
{
	uint2 res = {};
	DParser_TryConsume(parser, TOKEN_LEFT_BRACE);
	res.x = (u32)StrToInt(DParser_ConsumeLexeme(parser));
	DParser_TryConsume(parser, TOKEN_COMMA);
	res.y = (u32)StrToInt(DParser_ConsumeLexeme(parser));
	DParser_TryConsume(parser, TOKEN_RIGHT_BRACE);
	return res;
}

static void DParser_ConsumeFloats( DParser &parser, f32 *values, u32 count )
{
	DParser_TryConsume(parser, TOKEN_LEFT_BRACE);
	for (u32 i = 0; i < count && !DParser_IsNextToken(parser, TOKEN_RIGHT_BRACE); ++i)
	{
		values[i] = DParser_ConsumeF32(parser);
		DParser_TryConsume(parser, TOKEN_COMMA);
	}
	DParser_TryConsume(parser, TOKEN_RIGHT_BRACE);
}

static float2 DParser_ConsumeFloat2( DParser &parser )
{
	float2 res = {};
	DParser_ConsumeFloats(parser, res.vec, 2);
	return res;
}

static float3 DParser_ConsumeFloat3( DParser &parser )
{
	float3 res = {};
	DParser_ConsumeFloats(parser, res.vec, 3);
	return res;
}

static float4 DParser_ConsumeFloat4( DParser &parser )
{
	float4 res = {};
	DParser_ConsumeFloats(parser, res.vec, 4);
	return res;
}

static int2 DParser_ConsumeInt2( DParser &parser )
{
	int2 res = {};
	DParser_TryConsume(parser, TOKEN_LEFT_BRACE);
	res.x = DParser_ConsumeI32(parser);
	DParser_TryConsume(parser, TOKEN_COMMA);
	res.y = DParser_ConsumeI32(parser);
	DParser_TryConsume(parser, TOKEN_RIGHT_BRACE);
	return res;
}

static void DParser_ConsumeTiles( DParser &parser, LayerDesc &layer )
{
	Arena &arena = *parser.arena;

	DParser_TryConsume(parser, TOKEN_LEFT_BRACE);

	// Tiles are pushed contiguously (nothing else allocates from the arena in this loop)
	layer.tiles = (TileDesc*)(arena.base + arena.used);
	layer.tileCount = 0;

	while ( DParser_TryConsume(parser, TOKEN_LEFT_BRACE) && !DParser_HasFinished(parser) )
	{
		TileDesc &tile = *PushStruct(arena, TileDesc);
		tile.x = I32ToI16(DParser_ConsumeI32(parser));
		DParser_TryConsume(parser, TOKEN_COMMA);
		tile.y = I32ToI16(DParser_ConsumeI32(parser));
		DParser_TryConsume(parser, TOKEN_COMMA);
		tile.collider = DParser_ConsumeU32(parser); // Raw view; a sprite layer reads it back as spriteId
		DParser_TryConsume(parser, TOKEN_RIGHT_BRACE);
		DParser_TryConsume(parser, TOKEN_COMMA);
		layer.tileCount++;
	}

	DParser_TryConsume(parser, TOKEN_RIGHT_BRACE);
}

static void DParser_ConsumeScriptProperties( DParser &parser, ComponentDesc &script );

static void DParser_ConsumeProperty( DParser &parser, const ReflexMember &member, void *field )
{
	if ( !member.ops->parse(parser, member, field) ) {
		LOG(Warning, "Property <%s> has a value that is not a valid <%s>.\n", member.name, member.typeName);
	}
}

// False when the struct has no such member, leaving the value for the caller to handle or skip
static bool DParser_ConsumeStructField( DParser &parser, const ReflexStruct &reflexStruct, void *structPtr, String field )
{
	const ReflexMember *member = FindProperty(reflexStruct, field);
	if ( !member || (member->meta.flags & ReflexMetaFlag_Bin) ) {
		return false;
	}

	DParser_ConsumeProperty(parser, *member, ReflexGetMemberPtr(structPtr, member));
	return true;
}

static void DParser_SkipUnknownField( DParser &parser, const ReflexStruct &reflexStruct, String field )
{
	LOG(Warning, "<%s> has no property <%.*s>, its value is skipped.\n", reflexStruct.name, field.size, field.str);
	DParser_SkipFieldValue(parser);
}

static void DParser_ConsumeStruct( DParser &parser, const ReflexStruct &reflexStruct, void *structPtr )
{
	DParser_TryConsume(parser, TOKEN_LEFT_BRACE);

	String field;
	while ( DParser_NextField(parser, field) )
	{
		if ( !DParser_ConsumeStructField(parser, reflexStruct, structPtr, field) ) {
			DParser_SkipUnknownField(parser, reflexStruct, field);
		}
	}
}

// Parses "{ .prop = value, ... }" into freshly pooled properties, matched against `type`'s members by name.
static PropertyDescArray DParser_ConsumePropertyDescArray( DParser &parser, const ReflexStruct &type )
{
	// Each member is stored at most once, so the members bound the properties before any is read
	PropertyDescArray properties = AllocEmptyArray(parser.propertyPool, type.memberCount);

	DParser_TryConsume(parser, TOKEN_LEFT_BRACE);

	String field;
	while ( DParser_NextField(parser, field) )
	{
		const ReflexMember *member = FindProperty(type, field);
		if ( !member ) {
			LOG(Warning, "<%s> has no property <%.*s>, its value is skipped.\n", type.name, field.size, field.str);
			DParser_SkipFieldValue(parser);
		} else if ( ReflexGetTypeSize(member->reflexId) > MAX_PROPERTY_VALUE_SIZE ) {
			LOG(Warning, "<%s> property <%s> is too large to be stored, its value is skipped.\n", type.name, member->name);
			DParser_SkipFieldValue(parser);
		} else {
			PropertyDesc *property = nullptr;
			for (u32 i = 0; i < properties.count && !property; ++i) {
				if ( StrEq(properties[i].name, member->name) ) {
					property = &properties[i];
				}
			}
			if ( !property ) {
				property = PushArrayElement(properties);
				*property = {
					.name = PushString(*parser.arena, member->name),
					.type = member->reflexId,
				};
			}
			DParser_ConsumeProperty(parser, *member, property->value);
		}
	}

	return properties;
}

static void DParser_ConsumeEntityComponent( DParser &parser, EntityDesc &entity, ComponentType componentType )
{
	const ReflexStruct *type = ComponentReflexStruct(componentType);
	if ( !type ) {
		LOG(Warning, "Component <%s> has no reflected descriptor, it is skipped.\n", ComponentNames[componentType]);
	}

	ComponentDesc *component = type ? PushComponentDesc(entity.components, componentType) : nullptr;
	if ( component ) {
		component->properties = DParser_ConsumePropertyDescArray(parser, *type);
	} else {
		DParser_SkipFieldValue(parser);
	}
}

static void DParser_ConsumeEntityScript( DParser &parser, EntityDesc &entity )
{
	DParser_TryConsume(parser, TOKEN_LEFT_BRACE);

	ComponentDesc scriptComponentDesc = {};

	String field;
	while ( DParser_NextField(parser, field) )
	{
		static const String sName = MakeString("name");
		static const String sProperties = MakeString("properties");

		if ( StrEq( field, sName ) ) {
			scriptComponentDesc.scriptName = PushString(*parser.arena, DParser_ConsumeString(parser));
		} else if ( StrEq( field, sProperties ) ) {
			DParser_ConsumeScriptProperties(parser, scriptComponentDesc);
		} else {
			LOG(Warning, "Unknown script field <%.*s>.\n", field.size, field.str);
			DParser_SkipFieldValue(parser);
		}
	}

	// The name is what AddScript resolves the component from, so a block without one
	// leaves the entity scriptless rather than handing it a null to look up
	if ( !scriptComponentDesc.scriptName ) {
		LOG(Warning, "An entity has a script without a name, it is ignored.\n");
		return;
	}

	if ( ComponentDesc *component = PushComponentDesc(entity.components, ComponentType_Script) ) {
		component->scriptName = scriptComponentDesc.scriptName;
		component->properties = scriptComponentDesc.properties;
	}
}

static void DParser_ConsumeEntityField( DParser &parser, String field, EntityDesc &entity )
{
	for (u32 type = 0; type < ComponentType_Count; ++type)
	{
		if ( StrEq( field, ComponentFieldNames[type] ) )
		{
			if ( type == ComponentType_Script ) {
				DParser_ConsumeEntityScript(parser, entity);
			} else {
				DParser_ConsumeEntityComponent(parser, entity, (ComponentType)type);
			}
			return;
		}
	}

	const ReflexStruct &entityType = *ReflexGetStruct(ReflexID_EntityDesc);
	if ( !DParser_ConsumeStructField(parser, entityType, &entity, field) ) {
		DParser_SkipUnknownField(parser, entityType, field);
	}
}


static void DParser_ConsumePrefabEntities( DParser &parser, PrefabDesc &prefab )
{
	DParser_TryConsume(parser, TOKEN_LEFT_BRACE);

	prefab.entities = AllocEmptyArray(parser.entityPool, MAX_PREFAB_ENTITIES);

	while ( DParser_TryConsume(parser, TOKEN_LEFT_BRACE) && !DParser_HasFinished(parser) )
	{
		EntityDesc entityDesc = {
			.components = AllocEmptyArray(parser.componentPool, ComponentType_Count),
		};

		String field;
		while ( DParser_NextField(parser, field) )
		{
			DParser_ConsumeEntityField(parser, field, entityDesc);
		}

		DParser_TryConsume(parser, TOKEN_COMMA);

		if ( EntityDesc *entity = PushArrayElement(prefab.entities) ) {
			*entity = entityDesc;
		}
	}

	DParser_TryConsume(parser, TOKEN_RIGHT_BRACE);
}

static void DParser_ConsumeRoomLayers( DParser &parser, RoomDesc &room )
{
	DParser_TryConsume(parser, TOKEN_LEFT_BRACE);

	while ( DParser_TryConsume(parser, TOKEN_LEFT_BRACE) && !DParser_HasFinished(parser) )
	{
		LayerDesc layerDesc = {};
		const ReflexStruct &layerType = *ReflexGetStruct(ReflexID_LayerDesc);

		String field;
		while ( DParser_NextField(parser, field) )
		{
			if ( StrEq( field, "tiles" ) ) {
				DParser_ConsumeTiles(parser, layerDesc);
			} else if ( !DParser_ConsumeStructField(parser, layerType, &layerDesc, field) ) {
				DParser_SkipUnknownField(parser, layerType, field);
			}
		}

		DParser_TryConsume(parser, TOKEN_COMMA);

		if ( room.layerCount < ARRAY_COUNT(room.layers) ) {
			room.layers[room.layerCount++] = layerDesc;
		}
	}

	DParser_TryConsume(parser, TOKEN_RIGHT_BRACE);
}

// Parsing runs before RegisterScripts, so the script's layout comes from reflex by name. That
// name is the reason .name has to come before .properties in the script block.
static void DParser_ConsumeScriptProperties( DParser &parser, ComponentDesc &scriptComponentDesc )
{
	const ReflexStruct *type = scriptComponentDesc.scriptName ? ReflexGetStructFromName(scriptComponentDesc.scriptName) : nullptr;
	if ( !type ) {
		LOG(Warning, "Script <%s> is not reflected, its properties are skipped.\n", scriptComponentDesc.scriptName ? scriptComponentDesc.scriptName : "");
		DParser_SkipFieldValue(parser);
		return;
	}

	scriptComponentDesc.properties = DParser_ConsumePropertyDescArray(parser, *type);
}

static void DParser_ConsumeUntil( DParser &parser, DTokenId tokenId )
{
	while ( !DParser_IsNextToken( parser, tokenId ) && !DParser_HasFinished( parser ) )
	{
		DParser_Consume( parser );
	}
	while ( DParser_TryConsume( parser, tokenId ) ) {
		// Do nothing, just consume the expected token
	}
}

static const String sSceneStr = MakeString("Scene");
static const String sMaterialStr = MakeString("Material");
static const String sTextureStr = MakeString("Texture");
static const String sFontStr = MakeString("Font");
static const String sSpriteStr = MakeString("Sprite");
static const String sParticleEffectStr = MakeString("ParticleEffect");
static const String sEntityStr = MakeString("Entity");
static const String sPrefabStr = MakeString("Prefab");
static const String sRoomStr = MakeString("Room");
static const String sAudioClipStr = MakeString("AudioClip");
static const String sMusicFileStr = MakeString("MusicFile");

static void DParseDescriptors(DParser &parser, bool countOnly)
{
	AssetDescriptors &descriptors = *parser.descriptors;

	while ( !DParser_HasFinished( parser ) )
	{
		if ( DParser_TryConsume(parser, TOKEN_IDENTIFIER) )
		{
			const String type = DParser_GetPreviousToken(parser).lexeme;

			// Scene
			if ( StrEq(type, sSceneStr) ) {
				if ( countOnly ) goto parse_descriptors_continue;

				DParser_ConsumeLexeme( parser ); // The name, unused for now
				DParser_TryConsume( parser, TOKEN_EQUAL );
				DParser_ConsumeStruct( parser, *ReflexGetStruct(ReflexID_SceneDesc), &descriptors.sceneDesc );

			// Texture
			} else if ( StrEq(type, sTextureStr) ) {

				const u32 index = descriptors.textureDescCount++;
				if ( countOnly ) goto parse_descriptors_continue;

				Texture &desc = descriptors.textureDescs[index];
				const String name = DParser_ConsumeLexeme( parser );
				desc.name = PushString(*parser.arena, name);
				DParser_TryConsume( parser, TOKEN_EQUAL );
				DParser_ConsumeStruct( parser, *ReflexGetStruct(ReflexID_Texture), &desc );

			// Font
			} else if ( StrEq(type, sFontStr) ) {

				const u32 index = descriptors.fontDescCount++;
				if ( countOnly ) goto parse_descriptors_continue;

				Font &desc = descriptors.fontDescs[index];
				const String name = DParser_ConsumeLexeme( parser );
				desc.name = PushString(*parser.arena, name);
				DParser_TryConsume( parser, TOKEN_EQUAL );
				DParser_ConsumeStruct( parser, *ReflexGetStruct(ReflexID_Font), &desc );

			// Material
			} else if ( StrEq(type, sMaterialStr) ) {

				const u32 index = descriptors.materialDescCount++;
				if ( countOnly ) goto parse_descriptors_continue;

				Material &desc = descriptors.materialDescs[index];
				const String name = DParser_ConsumeLexeme( parser );
				desc.name = PushString(*parser.arena, name);
				DParser_TryConsume( parser, TOKEN_EQUAL );
				DParser_ConsumeStruct( parser, *ReflexGetStruct(ReflexID_Material), &desc );

			// Sprite
			} else if ( StrEq(type, sSpriteStr) ) {

				const u32 index = descriptors.spriteDescCount++;
				if ( countOnly ) goto parse_descriptors_continue;

				Sprite &desc = descriptors.spriteDescs[index];
				const String name = DParser_ConsumeLexeme( parser );
				desc.name = PushString(*parser.arena, name);
				DParser_TryConsume( parser, TOKEN_EQUAL );
				DParser_ConsumeStruct( parser, *ReflexGetStruct(ReflexID_Sprite), &desc );

			// ParticleEffect
			} else if ( StrEq(type, sParticleEffectStr) ) {

				const u32 index = descriptors.particleEffectDescCount++;
				if ( countOnly ) goto parse_descriptors_continue;

				ParticleEffect &desc = descriptors.particleEffectDescs[index];
				const String name = DParser_ConsumeLexeme( parser );
				desc.name = PushString(*parser.arena, name);
				DParser_TryConsume( parser, TOKEN_EQUAL );
				DParser_ConsumeStruct( parser, *ReflexGetStruct(ReflexID_ParticleEffect), &desc );

			// Entity
			} else if ( StrEq(type, sEntityStr) ) {

				const u32 index = descriptors.entityDescCount++;
				if ( countOnly ) goto parse_descriptors_continue;

				EntityDesc &desc = descriptors.entityDescs[index];
				const String name = DParser_ConsumeLexeme( parser );
				desc.name = PushString(*parser.arena, name);
				desc.components = AllocEmptyArray(parser.componentPool, ComponentType_Count);
				DParser_TryConsume( parser, TOKEN_EQUAL );
				DParser_TryConsume( parser, TOKEN_LEFT_BRACE );
				String field;
				while ( DParser_NextField( parser, field ) )
				{
					DParser_ConsumeEntityField( parser, field, desc );
				}

			// Prefab
			} else if ( StrEq(type, sPrefabStr) ) {

				const u32 index = descriptors.prefabDescCount++;
				if ( countOnly ) goto parse_descriptors_continue;

				PrefabDesc &desc = descriptors.prefabDescs[index];
				const String name = DParser_ConsumeLexeme( parser );
				desc.name = PushString(*parser.arena, name);
				DParser_TryConsume( parser, TOKEN_EQUAL );
				DParser_TryConsume( parser, TOKEN_LEFT_BRACE );
				const ReflexStruct &prefabType = *ReflexGetStruct(ReflexID_Prefab);
				String field;
				while ( DParser_NextField( parser, field ) )
				{
					if ( StrEq( field, "entities" ) ) {
						DParser_ConsumePrefabEntities(parser, desc);
					} else if ( !DParser_ConsumeStructField(parser, prefabType, &desc, field) ) {
						DParser_SkipUnknownField(parser, prefabType, field);
					}
				}

			// Room
			} else if ( StrEq(type, sRoomStr) ) {

				const u32 index = descriptors.roomDescCount++;
				if ( countOnly ) goto parse_descriptors_continue;

				RoomDesc &desc = descriptors.roomDescs[index];
				const String name = DParser_ConsumeLexeme( parser );
				desc.name = PushString(*parser.arena, name);
				DParser_TryConsume( parser, TOKEN_EQUAL );
				DParser_TryConsume( parser, TOKEN_LEFT_BRACE );
				const ReflexStruct &roomType = *ReflexGetStruct(ReflexID_RoomDesc);
				String field;
				while ( DParser_NextField( parser, field ) )
				{
					if ( StrEq( field, "layers" ) ) {
						DParser_ConsumeRoomLayers(parser, desc);
					} else if ( !DParser_ConsumeStructField(parser, roomType, &desc, field) ) {
						DParser_SkipUnknownField(parser, roomType, field);
					}
				}

			// AudioClip
			} else if ( StrEq(type, sAudioClipStr) ) {

				const u32 index = descriptors.audioClipDescCount++;
				if ( countOnly ) goto parse_descriptors_continue;

				AudioClip &desc = descriptors.audioClipDescs[index];
				const String name = DParser_ConsumeLexeme( parser );
				desc.name = PushString(*parser.arena, name);
				DParser_TryConsume( parser, TOKEN_EQUAL );
				DParser_ConsumeStruct( parser, *ReflexGetStruct(ReflexID_AudioClip), &desc );

			// MusicFile
			} else if ( StrEq(type, sMusicFileStr) ) {

				const u32 index = descriptors.musicFileDescCount++;
				if ( countOnly ) goto parse_descriptors_continue;

				MusicFile &desc = descriptors.musicFileDescs[index];
				const String name = DParser_ConsumeLexeme( parser );
				desc.name = PushString(*parser.arena, name);
				DParser_TryConsume( parser, TOKEN_EQUAL );
				DParser_ConsumeStruct( parser, *ReflexGetStruct(ReflexID_MusicFile), &desc );

			// Unknown
			} else {
				LOG(Warning, "Unexpected descriptor\n");
			}

			parse_descriptors_continue:

			DParser_ConsumeUntil(parser, TOKEN_SEMICOLON);
		}
		else
		{
			DParser_Consume( parser );
		}
	}
}

AssetDescriptors ParseDescriptors(const char *filepath, Arena &arena)
{
	AssetDescriptors descriptors = {};
	descriptors.sceneDesc.ambientLight = Float3(1.0f); // a file without the field predates it
	DataChunk *chunk = PushFile( arena, filepath );

	if ( chunk )
	{
		DTokenList tokenList = DScan(arena, (const char *)chunk->bytes, chunk->size);
		if ( tokenList.valid )
		{
			DParser parser = DParser_Init(tokenList, arena, descriptors);
			DParseDescriptors(parser, true);

			if (!parser.hasErrors)
			{
				// Reserve memory and reset counts
				descriptors.textureDescs = PushZeroArray(arena, Texture, descriptors.textureDescCount);
				descriptors.textureDescCount = 0;
				descriptors.fontDescs = PushZeroArray(arena, Font, descriptors.fontDescCount);
				descriptors.fontDescCount = 0;
				descriptors.spriteDescs = PushZeroArray(arena, Sprite, descriptors.spriteDescCount + 1);
				descriptors.spriteDescCount = 0;
				descriptors.materialDescs = PushZeroArray(arena, Material, descriptors.materialDescCount);
				descriptors.materialDescCount = 0;
				descriptors.particleEffectDescs = PushZeroArray(arena, ParticleEffect, descriptors.particleEffectDescCount);
				descriptors.particleEffectDescCount = 0;
				descriptors.entityDescs = PushZeroArray(arena, EntityDesc, descriptors.entityDescCount);
				descriptors.entityDescCount = 0;
				descriptors.prefabDescs = PushZeroArray(arena, PrefabDesc, descriptors.prefabDescCount);
				descriptors.prefabDescCount = 0;
				descriptors.roomDescs = PushZeroArray(arena, RoomDesc, descriptors.roomDescCount);
				descriptors.roomDescCount = 0;
				descriptors.audioClipDescs = PushZeroArray(arena, AudioClip, descriptors.audioClipDescCount);
				descriptors.audioClipDescCount = 0;
				descriptors.musicFileDescs = PushZeroArray(arena, MusicFile, descriptors.musicFileDescCount);
				descriptors.musicFileDescCount = 0;

				parser = DParser_Init(tokenList, arena, descriptors);
				DParseDescriptors(parser, false);
				descriptors.valid = !parser.hasErrors;

				if ( parser.hasErrors )
				{
					LOG(Error, "Could not parser tokens: %s\n", filepath);
				}
			}
			else
			{
				LOG(Error, "Could not parse tokens for counts: %s\n", filepath);
			}
		}
		else
		{
			LOG(Error, "Could not scan tokens: %s\n", filepath);
		}
	}
	else
	{
		LOG(Warning, "Could not open file: %s\n", filepath);
	}

	return descriptors;
}










#endif // USE_DATA_BUILD

////////////////////////////////////////////////////////////////////////
// Binary output

u32 PostIncrement(u32 *value, u32 incr)
{
	ASSERT( *value );
	u32 ret = *value;
	*value += incr;
	return ret;
}

struct DataStringPool
{
	char *str;
	u32 size;
};

static const char *DataInternString( DataStringPool &stringPool, const char *str )
{
	if (!str) { return nullptr; }

	u32 offset = stringPool.size;
	char *dst = stringPool.str + offset;
	while (*str) { *dst++ = *str++; stringPool.size++; }
	*dst = '\0';
	stringPool.size++;
	const char *offsetPtr = (const char*)(uintptr_t)offset;
	return offsetPtr;
}

static const char *DataGetString( const char *stringPool, const char *offsetPtr )
{
	const char *str = offsetPtr ? stringPool + (uintptr_t)offsetPtr : nullptr;
	return str;
}

static bool IsCStringMember( const ReflexMember &member )
{
	return member.reflexId == ReflexID_CString && member.pointerCount == 0 && !member.isArray;
}

static u32 DataMemberSize( const ReflexMember &member )
{
	const u32 elemSize = member.pointerCount > 0 ? sizeof(void*) : ReflexGetTypeSize(member.reflexId);
	return member.isArray ? elemSize * member.arrayDim : elemSize;
}

static u32 DataPackedSize( const ReflexStruct &type )
{
	u32 size = 0;
	for (u32 i = 0; i < type.memberCount; ++i) {
		if ( !(type.members[i].meta.flags & ReflexMetaFlag_Dev) ) {
			size += DataMemberSize(type.members[i]);
		}
	}
	return size;
}

// Member by member, back to back, so neither padding nor the untagged members, which
// hold runtime state, reach the file
static void DataPackStruct( DataStringPool &stringPool, const ReflexStruct &type, u8 *dst, const void *src )
{
	for (u32 i = 0; i < type.memberCount; ++i)
	{
		const ReflexMember &member = type.members[i];
		if ( member.meta.flags & ReflexMetaFlag_Dev ) { continue; }
		const u32 memberSize = DataMemberSize(member);
		if ( IsCStringMember(member) ) {
			WritePtr(dst, DataInternString(stringPool, *(const char **)ReflexGetMemberPtr(src, &member)));
		} else {
			MemCopy(dst, ReflexGetMemberPtr(src, &member), memberSize);
		}
		dst += memberSize;
	}
}

static void DataUnpackStruct( const char *stringPool, const ReflexStruct &type, void *dst, const u8 *src )
{
	MemSet(dst, type.size, 0);
	for (u32 i = 0; i < type.memberCount; ++i)
	{
		const ReflexMember &member = type.members[i];
		if ( member.meta.flags & ReflexMetaFlag_Dev ) { continue; }
		const u32 memberSize = DataMemberSize(member);
		void *dstMember = ReflexGetMemberPtr(dst, &member);
		if ( IsCStringMember(member) ) {
			*(const char **)dstMember = DataGetString(stringPool, (const char *)ReadPtr(src));
		} else {
			MemCopy(dstMember, src, memberSize);
		}
		src += memberSize;
	}
}

static void *DataReadPackedArray( Arena &dataArena, File file, const char *stringPool, const ReflexStruct &type, u32 offset, u32 count )
{
	dataArena.used = AlignUp(dataArena.used, alignof(u64));
	u8 *structs = PushArray(dataArena, u8, count * type.size);
	Arena scratch = MakeSubArena(dataArena, "Scratch - OpenAssets");
	const u32 stride = DataPackedSize(type);
	const u8 *packed = PushDataFromFile(scratch, file, offset, count * stride);
	for (u32 i = 0; i < count; ++i)
	{
		DataUnpackStruct(stringPool, type, structs + i * type.size, packed + i * stride);
	}
	return structs;
}

#if USE_DATA_BUILD

static void BuildBinEntityDesc(BinEntityDesc &d, const EntityDesc &desc, DataStringPool &stringPool)
{
	d = {};
	d.id           = desc.id;
	d.name         = DataInternString(stringPool, desc.name);
	d.roomId       = desc.roomId;
	d.pos          = desc.pos;
	d.scale        = desc.scale;

	for (u32 i = 0; i < desc.components.count; ++i)
	{
		const ComponentDesc &component = desc.components[i];

		switch (component.type)
		{
			case ComponentType_Model:
			{
				ModelComponent model = {};
				ApplyPropertyDescArray(*ComponentReflexStruct(ComponentType_Model), &model, component.properties);
				d.components |= Component_Model;
				d.materialId = model.materialId;
				d.geometryType = model.geometryType;
				break;
			}

			case ComponentType_Sprite:
			{
				SpriteComponent sprite = {};
				ApplyPropertyDescArray(*ComponentReflexStruct(ComponentType_Sprite), &sprite, component.properties);
				d.components |= Component_Sprite;
				d.spriteId = sprite.spriteId;
				d.layerId = sprite.layerId;
				break;
			}

			case ComponentType_Light:
			{
				LightComponent light = {};
				ApplyPropertyDescArray(*ComponentReflexStruct(ComponentType_Light), &light, component.properties);
				d.components |= Component_Light;
				d.lightType = light.type;
				d.lightColor = light.color;
				d.lightIntensity = light.intensity;
				d.lightRadius = light.radius;
				d.lightZOffset = light.zOffset;
				break;
			}

			case ComponentType_Particles:
			{
				ParticlesComponent particles = {};
				ApplyPropertyDescArray(*ComponentReflexStruct(ComponentType_Particles), &particles, component.properties);
				d.components |= Component_Particles;
				d.particlesEffectId = particles.effectId;
				d.particlesPlayOnStart = particles.playOnStart;
				d.particlesPrewarm = particles.prewarm;
				break;
			}

			case ComponentType_Collider:
			{
				ColliderComponent collider = {};
				ApplyPropertyDescArray(*ComponentReflexStruct(ComponentType_Collider), &collider, component.properties);
				d.components |= Component_Collider;
				d.colliderSize = collider.size;
				d.colliderOffset = collider.offset;
				break;
			}

			case ComponentType_CameraRegion:
			{
				CameraRegionComponent region = {};
				ApplyPropertyDescArray(*ComponentReflexStruct(ComponentType_CameraRegion), &region, component.properties);
				d.components |= Component_CameraRegion;
				d.cameraRegionSize = region.size;
				d.cameraRegionOffset = region.offset;
				break;
			}

			case ComponentType_Trigger:
			{
				TriggerComponent trigger = {};
				ApplyPropertyDescArray(*ComponentReflexStruct(ComponentType_Trigger), &trigger, component.properties);
				d.components |= Component_Trigger;
				d.triggerSize = trigger.size;
				break;
			}

			case ComponentType_Rope:
			{
				RopeComponent rope = {};
				ApplyPropertyDescArray(*ComponentReflexStruct(ComponentType_Rope), &rope, component.properties);
				d.components |= Component_Rope;
				d.ropeSegmentCount = rope.segmentCount;
				d.ropeSegmentLength = rope.segmentLength;
				d.ropeSprite = rope.spriteId;
				d.ropeSpritePerSegment = rope.spritePerSegment;
				break;
			}

			case ComponentType_Script:
			{
				const PropertyDescArray &properties = component.properties;

				d.components |= Component_Script;

				BinScriptDesc &bs = d.script;
				bs.name = DataInternString(stringPool, component.scriptName);
				bs.propertyCount = Min(properties.count, (u32)ARRAY_COUNT(bs.properties));
				for (u32 p = 0; p < bs.propertyCount; ++p)
				{
					const PropertyDesc &property = properties[p];

					BinScriptPropertyDesc &pd = bs.properties[p];
					pd.name  = DataInternString(stringPool, property.name);
					pd.type  = property.type;
					MemCopy(pd.value, property.value, sizeof(pd.value));
				}
				break;
			}

			default:
				ASSERTMSG(false, "Component type %s has no binary format in BuildBinEntityDesc\n", ComponentNames[component.type]);
				break;
		}
	}
}

void BuildAssets(const AssetDescriptors &descriptors, const char *filepath, Arena tempArena)
{
	LOG(Info, "Build assets: %s\n", filepath);

	CreateDirectory( MakePath(ProjectDir, "build").str );

	FILE *file = fopen(filepath, "wb");
	if ( file )
	{
		u32 offset = sizeof( BinAssetsHeader );

		const ReflexStruct &sceneType = *ReflexGetStruct(ReflexID_SceneDesc);
		const u32 sceneSize = DataPackedSize(sceneType);
		const u32 sceneOffset = PostIncrement(&offset, sceneSize);

		const u32 shaderCount = descriptors.shaderDescCount;
		const u32 shadersSize = shaderCount * sizeof(BinShaderDesc);
		const u32 shadersOffset = PostIncrement(&offset, shadersSize);

		const u32 imageCount = descriptors.textureDescCount;
		const ReflexStruct &textureType = *ReflexGetStruct(ReflexID_Texture);
		const u32 imageStride = DataPackedSize(textureType);
		const u32 imagesSize = imageCount * imageStride;
		const u32 imagesOffset = PostIncrement(&offset, imagesSize);

		const u32 fontCount = descriptors.fontDescCount;
		const ReflexStruct &fontType = *ReflexGetStruct(ReflexID_Font);
		const u32 fontStride = DataPackedSize(fontType);
		const u32 fontsSize = fontCount * fontStride;
		const u32 fontsOffset = PostIncrement(&offset, fontsSize);

		const u32 audioClipCount = descriptors.audioClipDescCount;
		const ReflexStruct &audioClipType = *ReflexGetStruct(ReflexID_AudioClip);
		const u32 audioClipStride = DataPackedSize(audioClipType);
		const u32 audioClipsSize = audioClipCount * audioClipStride;
		const u32 audioClipsOffset = PostIncrement(&offset, audioClipsSize);

		const u32 musicFileCount = descriptors.musicFileDescCount;
		const ReflexStruct &musicFileType = *ReflexGetStruct(ReflexID_MusicFile);
		const u32 musicFileStride = DataPackedSize(musicFileType);
		const u32 musicFilesSize = musicFileCount * musicFileStride;
		const u32 musicFilesOffset = PostIncrement(&offset, musicFilesSize);

		const u32 rawFileCount = descriptors.rawFileCount;
		const ReflexStruct &rawFileType = *ReflexGetStruct(ReflexID_RawFile);
		const u32 rawFileStride = DataPackedSize(rawFileType);
		const u32 rawFilesSize = rawFileCount * rawFileStride;
		const u32 rawFilesOffset = PostIncrement(&offset, rawFilesSize);

		const u32 materialCount = descriptors.materialDescCount;
		const ReflexStruct &materialType = *ReflexGetStruct(ReflexID_Material);
		const u32 materialStride = DataPackedSize(materialType);
		const u32 materialsSize = materialCount * materialStride;
		const u32 materialsOffset = PostIncrement(&offset, materialsSize);

		const u32 spriteCount = descriptors.spriteDescCount;
		const ReflexStruct &spriteType = *ReflexGetStruct(ReflexID_Sprite);
		const u32 spriteStride = DataPackedSize(spriteType);
		const u32 spritesSize = spriteCount * spriteStride;
		const u32 spritesOffset = PostIncrement(&offset, spritesSize);

		const u32 particleEffectCount = descriptors.particleEffectDescCount;
		const ReflexStruct &particleEffectType = *ReflexGetStruct(ReflexID_ParticleEffect);
		const u32 particleEffectStride = DataPackedSize(particleEffectType);
		const u32 particleEffectsSize = particleEffectCount * particleEffectStride;
		const u32 particleEffectsOffset = PostIncrement(&offset, particleEffectsSize);

		const u32 entityCount = descriptors.entityDescCount;
		const u32 entitiesSize = entityCount * sizeof(BinEntityDesc);
		const u32 entitiesOffset = PostIncrement(&offset, entitiesSize);

		const u32 prefabCount = descriptors.prefabDescCount;
		const u32 prefabsSize = prefabCount * sizeof(BinPrefabDesc);
		const u32 prefabsOffset = PostIncrement(&offset, prefabsSize);

		const u32 roomCount = descriptors.roomDescCount;
		const u32 roomsSize = roomCount * sizeof(BinRoomDesc);
		const u32 roomsOffset = PostIncrement(&offset, roomsSize);

		const u32 maxStringPoolSize = KB(128);
		char *stringPoolBase = PushArray(tempArena, char, maxStringPoolSize);
		DataStringPool stringPool = { stringPoolBase, 1 }; // offset 0 is reserved for nullptr

		// Reserve space for asset descs
		BinShaderDesc *binShaderDescs = PushArray(tempArena, BinShaderDesc, shaderCount);
		u8 *binImageDescs = PushZeroArray(tempArena, u8, imagesSize);
		u8 *binFontDescs = PushZeroArray(tempArena, u8, fontsSize);
		u8 *binAudioClipDescs = PushZeroArray(tempArena, u8, audioClipsSize);
		u8 *binMusicFileDescs = PushZeroArray(tempArena, u8, musicFilesSize);
		u8 *binRawFileDescs = PushZeroArray(tempArena, u8, rawFilesSize);
		u8 *binMaterialDescs = PushZeroArray(tempArena, u8, materialsSize);
		u8 *binSpriteDescs = PushZeroArray(tempArena, u8, spritesSize);
		u8 *binParticleEffectDescs = PushZeroArray(tempArena, u8, particleEffectsSize);
		BinEntityDesc *binEntityDescs = PushArray(tempArena, BinEntityDesc, entityCount);
		BinPrefabDesc *binPrefabDescs = PushArray(tempArena, BinPrefabDesc, prefabCount);
		BinRoomDesc *binRoomDescs = PushArray(tempArena, BinRoomDesc, roomCount);

		// Prepare asset descs and write asset payloads

		fseek(file, offset, SEEK_SET);

		// Scene


		// Shaders
		for (u32 i = 0; i < shaderCount; ++i)
		{
			const ShaderSourceDesc &desc = descriptors.shaderDescs[i];

			char filepath[MAX_PATH_LENGTH];
			SPrintf(filepath, "%s/shaders/%s.spv", DataDir, desc.name);

			u64 payloadSize = 0;
			GetFileSize(filepath, payloadSize);

			BinShaderDesc &d = binShaderDescs[i];
			d.name       = DataInternString(stringPool, desc.name);
			d.entryPoint = DataInternString(stringPool, desc.entryPoint);
			d.type = desc.type;
			d.location.offset = PostIncrement(&offset, payloadSize);
			d.location.size = U64ToU32(payloadSize);

			Arena scratch = MakeSubArena(tempArena, "Scratch - BuildAssets");
			void *shaderPayload = PushSize(scratch, payloadSize);
			ReadEntireFile(filepath, shaderPayload, payloadSize);

			fwrite(shaderPayload, payloadSize, 1, file);
		}

		// Images
		for (u32 i = 0; i < imageCount; ++i)
		{
			const Texture &desc = descriptors.textureDescs[i];

			const FilePath imagePath = MakePath(AssetDir, desc.filename);

			byte *pixels;
			int texWidth, texHeight, texChannels;
			Arena scratch = MakeSubArena(tempArena, "Scratch - BuildAssets");
			ImagePixels imagePixels = {};
			if ( ReadImagePixels(scratch, imagePath.str, imagePixels) )
			{
				pixels = imagePixels.pixels;
				texWidth = imagePixels.width;
				texHeight = imagePixels.height;
				texChannels = imagePixels.channelCount;
			}
			else
			{
				LOG(Error, "stbi_load failed to load %s\n", imagePath.str);
				static stbi_uc constPixels[] = {255, 0, 255, 255};
				pixels = constPixels;
				texWidth = texHeight = 1;
				texChannels = 4;
			}

			const u64 payloadSize = texWidth * texHeight * texChannels;

			Texture d = desc;
			d.width    = I32ToU16(texWidth);
			d.height   = I32ToU16(texHeight);
			d.channels = I32ToU8(texChannels);
			d.location.offset = PostIncrement(&offset, payloadSize);
			d.location.size   = U64ToU32(payloadSize);
			DataPackStruct(stringPool, textureType, binImageDescs + i * imageStride, &d);

			fwrite(pixels, payloadSize, 1, file);
		}

		// Fonts
		for (u32 i = 0; i < fontCount; ++i)
		{
			const Font &desc = descriptors.fontDescs[i];

			const FilePath path = MakePath(desc.flags & AssetFlag_Builtin ? ProjectDir : AssetDir, desc.filename);

			Font d = desc;

			Arena scratch = MakeSubArena(tempArena, "Scratch - BuildAssets");
			DataChunk *fileChunk = PushFile(scratch, path.str);
			if ( fileChunk )
			{
				const u64 payloadSize = fileChunk->size;
				d.location.offset = PostIncrement(&offset, payloadSize);
				d.location.size   = U64ToU32(payloadSize);
				fwrite(fileChunk->bytes, payloadSize, 1, file);
			}
			else
			{
				LOG(Error, "Could not read font file %s, it is packed empty.\n", path.str);
			}

			DataPackStruct(stringPool, fontType, binFontDescs + i * fontStride, &d);
		}

		// AudioClips
		for (u32 i = 0; i < audioClipCount; ++i)
		{
			const AudioClip &desc = descriptors.audioClipDescs[i];

			const FilePath path = MakePath(AssetDir, desc.filename);

			AudioClip audioClip;
			Arena scratch = MakeSubArena(tempArena, "Scratch - BuildAssets");
			void *samples = nullptr;
			const bool ok = LoadAudioClipFromWAVFile(path.str, scratch, audioClip, &samples);

			const u64 payloadSize = audioClip.sampleCount * audioClip.sampleSize;

			AudioClip d = desc;
			d.sampleCount     = audioClip.sampleCount;
			d.samplingRate    = audioClip.samplingRate;
			d.sampleSize      = audioClip.sampleSize;
			d.channelCount    = audioClip.channelCount;
			d.location.offset = PostIncrement(&offset, payloadSize);
			d.location.size   = U64ToU32(payloadSize);
			DataPackStruct(stringPool, audioClipType, binAudioClipDescs + i * audioClipStride, &d);

			if ( ok ) {
				fwrite(samples, payloadSize, 1, file);
			} else {
				fseek(file, payloadSize, SEEK_CUR);
			}
		}

		// MusicFiles
		for (u32 i = 0; i < musicFileCount; ++i)
		{
			const MusicFile &desc = descriptors.musicFileDescs[i];

			const FilePath path = MakePath(AssetDir, desc.filename);

			Arena scratch = MakeSubArena(tempArena, "Scratch - BuildAssets");
			DataChunk *fileChunk = PushFile(scratch, path.str);
			if ( !fileChunk ) {
				continue;
			}

			const u64 payloadSize = fileChunk->size;

			MusicFile d = desc;
			d.location.offset = PostIncrement(&offset, payloadSize);
			d.location.size   = U64ToU32(payloadSize);
			DataPackStruct(stringPool, musicFileType, binMusicFileDescs + i * musicFileStride, &d);

			fwrite(fileChunk->bytes, payloadSize, 1, file);
		}

		// RawFiles
		for (u32 i = 0; i < rawFileCount; ++i)
		{
			const char *rawFileName = descriptors.rawFileNames[i];

			const FilePath path = MakePath(AssetDir, rawFileName);

			RawFile d = { .name = rawFileName };

			Arena scratch = MakeSubArena(tempArena, "Scratch - BuildAssets");
			DataChunk *fileChunk = PushFile(scratch, path.str);
			if ( !fileChunk ) {
				LOG(Error, "Could not read raw file %s, it is packed empty.\n", path.str);
				DataPackStruct(stringPool, rawFileType, binRawFileDescs + i * rawFileStride, &d);
				continue;
			}

			const u64 payloadSize = fileChunk->size;

			d.location.offset = PostIncrement(&offset, payloadSize);
			d.location.size   = U64ToU32(payloadSize);
			DataPackStruct(stringPool, rawFileType, binRawFileDescs + i * rawFileStride, &d);

			fwrite(fileChunk->bytes, payloadSize, 1, file);
		}

		// Materials
		for (u32 i = 0; i < materialCount; ++i)
		{
			DataPackStruct(stringPool, materialType, binMaterialDescs + i * materialStride, &descriptors.materialDescs[i]);
		}

		// Sprites
		for (u32 i = 0; i < spriteCount; ++i)
		{
			DataPackStruct(stringPool, spriteType, binSpriteDescs + i * spriteStride, &descriptors.spriteDescs[i]);
		}

		// ParticleEffects
		for (u32 i = 0; i < particleEffectCount; ++i)
		{
			DataPackStruct(stringPool, particleEffectType, binParticleEffectDescs + i * particleEffectStride, &descriptors.particleEffectDescs[i]);
		}

		// Entities
		for (u32 i = 0; i < entityCount; ++i)
		{
			BuildBinEntityDesc(binEntityDescs[i], descriptors.entityDescs[i], stringPool);
		}

		// Prefabs
		for (u32 i = 0; i < prefabCount; ++i)
		{
			const PrefabDesc &desc = descriptors.prefabDescs[i];

			BinPrefabDesc &d = binPrefabDescs[i];
			d = {};
			d.id = desc.id;
			d.name = DataInternString(stringPool, desc.name);
			d.entityCount = Min(desc.entities.count, (u32)ARRAY_COUNT(d.entities));

			for (u32 e = 0; e < d.entityCount; ++e)
			{
				BuildBinEntityDesc(d.entities[e], desc.entities[e], stringPool);
			}
		}

		// Rooms (tile payloads continue after the last written payload)
		for (u32 i = 0; i < roomCount; ++i)
		{
			const RoomDesc &desc = descriptors.roomDescs[i];

			BinRoomDesc &d = binRoomDescs[i];
			d = {};
			d.id         = desc.id;
			d.name       = DataInternString(stringPool, desc.name);
			d.layerCount = desc.layerCount;

			for (u32 l = 0; l < desc.layerCount; ++l)
			{
				const LayerDesc &layer = desc.layers[l];
				const u64 payloadSize = layer.tileCount * sizeof(TileDesc);

				BinLayerDesc &ld = d.layers[l];
				ld.id           = layer.id;
				ld.name         = DataInternString(stringPool, layer.name);
				ld.isBase       = layer.isBase ? 1 : 0;
				ld.visible      = layer.visible ? 1 : 0;
				ld.isCollider   = layer.isCollider ? 1 : 0;
				ld.isBackground = layer.isBackground ? 1 : 0;
				ld.tiles.offset = PostIncrement(&offset, payloadSize);
				ld.tiles.size   = U64ToU32(payloadSize);

				if ( payloadSize > 0 ) {
					fwrite(layer.tiles, payloadSize, 1, file);
				}
			}
		}

		// Write string pool after payloads
		const u32 stringPoolOffset = offset;
		const u32 stringPoolSize   = stringPool.size;
		fwrite(stringPool.str, stringPoolSize, 1, file);

		// Write asset descs
		fseek(file, sceneOffset, SEEK_SET);
		u8 *binSceneDesc = PushZeroArray(tempArena, u8, sceneSize);
		DataPackStruct(stringPool, sceneType, binSceneDesc, &descriptors.sceneDesc);
		fwrite(binSceneDesc,      sceneSize,                    1,              file);
		fwrite(binShaderDescs,    sizeof(binShaderDescs[0]),    shaderCount,    file);
		fwrite(binImageDescs,     imagesSize,                   1,              file);
		fwrite(binFontDescs,      fontsSize,                    1,              file);
		fwrite(binAudioClipDescs, audioClipsSize,               1,              file);
		fwrite(binMusicFileDescs, musicFilesSize,               1,              file);
		fwrite(binRawFileDescs,   rawFilesSize,                 1,              file);
		fwrite(binMaterialDescs,  materialsSize,                1,              file);
		fwrite(binSpriteDescs,    spritesSize,                  1,              file);
		fwrite(binParticleEffectDescs, particleEffectsSize,     1,              file);
		fwrite(binEntityDescs,    sizeof(binEntityDescs[0]),    entityCount,    file);
		fwrite(binPrefabDescs,    sizeof(binPrefabDescs[0]),    prefabCount,    file);
		fwrite(binRoomDescs,      sizeof(binRoomDescs[0]),      roomCount,      file);

		// Write file header last (string pool offset is now known)
		const BinAssetsHeader fileHeader = {
			.magicNumber      = U32FromChars('I', 'R', 'I', 'S'),
			.version          = BinAssetsVersion,
			.sceneOffset      = sceneOffset,
			.shadersOffset    = shadersOffset,
			.shaderCount      = shaderCount,
			.imagesOffset     = imagesOffset,
			.imageCount       = imageCount,
			.fontsOffset      = fontsOffset,
			.fontCount        = fontCount,
			.audioClipsOffset = audioClipsOffset,
			.audioClipCount   = audioClipCount,
			.musicFilesOffset = musicFilesOffset,
			.musicFileCount   = musicFileCount,
			.rawFilesOffset   = rawFilesOffset,
			.rawFileCount     = rawFileCount,
			.materialsOffset  = materialsOffset,
			.materialCount    = materialCount,
			.spritesOffset    = spritesOffset,
			.spriteCount      = spriteCount,
			.particleEffectsOffset = particleEffectsOffset,
			.particleEffectCount   = particleEffectCount,
			.entitiesOffset   = entitiesOffset,
			.entityCount      = entityCount,
			.prefabsOffset    = prefabsOffset,
			.prefabCount      = prefabCount,
			.roomsOffset      = roomsOffset,
			.roomCount        = roomCount,
			.stringPoolOffset = stringPoolOffset,
			.stringPoolSize   = stringPoolSize,
		};
		fseek(file, 0, SEEK_SET);
		fwrite(&fileHeader, sizeof(fileHeader), 1, file);

		fclose(file);
	}
}

#endif // USE_DATA_BUILD










////////////////////////////////////////////////////////////////////////
// Binary loading

static void ResolveBinEntityStrings(BinEntityDesc &d, const char *stringPool)
{
	d.name = DataGetString(stringPool, d.name);

	if (d.components & Component_Script)
	{
		BinScriptDesc &bs = d.script;
		bs.name = DataGetString(stringPool, bs.name);
		for (u32 p = 0; p < bs.propertyCount && p < ARRAY_COUNT(bs.properties); ++p) {
			bs.properties[p].name = DataGetString(stringPool, bs.properties[p].name);
		}
	}
}

BinAssets OpenAssets(Arena &dataArena, const char *filepath)
{
	BinAssets assets = {};

	File file = OpenFile( filepath, FileModeRead );
	if ( !file.isOpen ) {
		LOG( Error, "Could not open file %s\n", filepath );
		QUIT_ABNORMALLY();
	}

	if ( !ReadFromFile( file, &assets.header, sizeof(BinAssetsHeader) ) )
	{
		LOG( Error, "Could not read file header from file %s\n", filepath );
		QUIT_ABNORMALLY();
	}

	if (assets.header.magicNumber != U32FromChars('I', 'R', 'I', 'S'))
	{
		LOG( Error, "Wrong magic number in file %s\n", filepath );
		QUIT_ABNORMALLY();
	}

	if (assets.header.version != BinAssetsVersion)
	{
		LOG( Error, "Wrong version (%u, expected %u) in file %s. Rebuild the data files.\n", assets.header.version, BinAssetsVersion, filepath );
		QUIT_ABNORMALLY();
	}

	assets.shaders = PushArray(dataArena, BinShader, assets.header.shaderCount);
	assets.entities = PushArray(dataArena, BinEntity, assets.header.entityCount);
	assets.prefabs = PushArray(dataArena, BinPrefab, assets.header.prefabCount);
	assets.rooms = PushZeroArray(dataArena, BinRoom, assets.header.roomCount);

	const char *stringPool = (const char*)PushDataFromFile(
		dataArena, file, assets.header.stringPoolOffset, assets.header.stringPoolSize);

	// Scene
	assets.scene = *(SceneDesc*)DataReadPackedArray(
		dataArena, file, stringPool, *ReflexGetStruct(ReflexID_SceneDesc), assets.header.sceneOffset, 1);

	// Shaders
	BinShaderDesc *binShaderDescs = (BinShaderDesc*)PushDataFromFile(
		dataArena, file, assets.header.shadersOffset, assets.header.shaderCount * sizeof(BinShaderDesc));
	for (u32 i = 0; i < assets.header.shaderCount; ++i)
	{
		BinShaderDesc &d = binShaderDescs[i];
		d.name       = DataGetString( stringPool, d.name );
		d.entryPoint = DataGetString( stringPool, d.entryPoint );
		assets.shaders[i].desc  = &d;
		assets.shaders[i].spirv = PushDataFromFile(dataArena, file, d.location.offset, d.location.size);
	}

	// Images
	assets.images = (Texture*)DataReadPackedArray(
		dataArena, file, stringPool, *ReflexGetStruct(ReflexID_Texture), assets.header.imagesOffset, assets.header.imageCount);
	for (u32 i = 0; i < assets.header.imageCount; ++i)
	{
		assets.images[i].flags = AssetFlag_Bin;
	}

	// Fonts
	assets.fonts = (Font*)DataReadPackedArray(
		dataArena, file, stringPool, *ReflexGetStruct(ReflexID_Font), assets.header.fontsOffset, assets.header.fontCount);
	for (u32 i = 0; i < assets.header.fontCount; ++i)
	{
		assets.fonts[i].flags = AssetFlag_Bin;
	}

	// AudioClips
	assets.audioClips = (AudioClip*)DataReadPackedArray(
		dataArena, file, stringPool, *ReflexGetStruct(ReflexID_AudioClip), assets.header.audioClipsOffset, assets.header.audioClipCount);
	for (u32 i = 0; i < assets.header.audioClipCount; ++i)
	{
		assets.audioClips[i].flags = AssetFlag_Bin;
	}

	// MusicFiles
	assets.musicFiles = (MusicFile*)DataReadPackedArray(
		dataArena, file, stringPool, *ReflexGetStruct(ReflexID_MusicFile), assets.header.musicFilesOffset, assets.header.musicFileCount);
	for (u32 i = 0; i < assets.header.musicFileCount; ++i)
	{
		assets.musicFiles[i].flags = AssetFlag_Bin;
	}

	// RawFiles
	assets.rawFiles = (RawFile*)DataReadPackedArray(
		dataArena, file, stringPool, *ReflexGetStruct(ReflexID_RawFile), assets.header.rawFilesOffset, assets.header.rawFileCount);

	// Materials
	assets.materials = (Material*)DataReadPackedArray(
		dataArena, file, stringPool, *ReflexGetStruct(ReflexID_Material), assets.header.materialsOffset, assets.header.materialCount);

	// Sprites
	if (assets.header.spriteCount > 0)
	{
		assets.sprites = (Sprite*)DataReadPackedArray(
			dataArena, file, stringPool, *ReflexGetStruct(ReflexID_Sprite), assets.header.spritesOffset, assets.header.spriteCount);
	}

	// ParticleEffects
	if (assets.header.particleEffectCount > 0)
	{
		assets.particleEffects = (ParticleEffect*)DataReadPackedArray(
			dataArena, file, stringPool, *ReflexGetStruct(ReflexID_ParticleEffect), assets.header.particleEffectsOffset, assets.header.particleEffectCount);
	}

	// Entities
	BinEntityDesc *entityDescs = (BinEntityDesc*)PushDataFromFile(
		dataArena, file, assets.header.entitiesOffset, assets.header.entityCount * sizeof(BinEntityDesc));
	for (u32 i = 0; i < assets.header.entityCount; ++i)
	{
		BinEntityDesc &d = entityDescs[i];
		ResolveBinEntityStrings(d, stringPool);
		assets.entities[i].desc = &d;
	}

	// Prefabs
	if (assets.header.prefabCount > 0)
	{
		BinPrefabDesc *prefabDescs = (BinPrefabDesc*)PushDataFromFile(
			dataArena, file, assets.header.prefabsOffset, assets.header.prefabCount * sizeof(BinPrefabDesc));
		for (u32 i = 0; i < assets.header.prefabCount; ++i)
		{
			BinPrefabDesc &d = prefabDescs[i];
			d.name = DataGetString(stringPool, d.name);
			for (u32 e = 0; e < d.entityCount && e < ARRAY_COUNT(d.entities); ++e)
			{
				ResolveBinEntityStrings(d.entities[e], stringPool);
			}
			assets.prefabs[i].desc = &d;
		}
	}

	// Rooms
	if (assets.header.roomCount > 0)
	{
		BinRoomDesc *roomDescs = (BinRoomDesc*)PushDataFromFile(
			dataArena, file, assets.header.roomsOffset, assets.header.roomCount * sizeof(BinRoomDesc));
		for (u32 i = 0; i < assets.header.roomCount; ++i)
		{
			BinRoomDesc &d = roomDescs[i];
			d.name = DataGetString(stringPool, d.name);
			assets.rooms[i].desc = &d;
			for (u32 l = 0; l < d.layerCount && l < ARRAY_COUNT(d.layers); ++l)
			{
				BinLayerDesc &ld = d.layers[l];
				ld.name = DataGetString(stringPool, ld.name);
				if (ld.tiles.size > 0)
				{
					assets.rooms[i].tiles[l] = (TileDesc*)PushDataFromFile(
						dataArena, file, ld.tiles.offset, ld.tiles.size);
				}
			}
		}
	}

	assets.file = file;

	return assets;
}

void CloseAssets(BinAssets &assets)
{
	if ( assets.file.isOpen )
	{
		CloseFile(assets.file);
	}
}

void PackageOpen(Engine &engine, const char *filepath)
{
	if (PushDataArenaState(engine))
	{
		engine.assets = OpenAssets(DataArena, filepath);
		engine.gfx.assetsFile = engine.assets.file;
		engine.localization.needsReload = true;
	}
}

void PackageClose(Engine &engine)
{
	if (engine.assets.file.isOpen)
	{
		CloseAssets(engine.assets);
		engine.gfx.assetsFile = {};
		PopDataArenaState(engine);
	}
}

static DataChunk *LoadRawFile(Engine &engine, Arena &arena, const char *filename)
{
	DataChunk *dataChunk = nullptr;

	if ( engine.assets.file.isOpen )
	{
		for (u32 i = 0; i < engine.assets.header.rawFileCount; ++i)
		{
			const RawFile &rawFile = engine.assets.rawFiles[i];
			if ( StrEq( rawFile.name, filename ) && rawFile.location.size > 0 )
			{
				byte *bytes = PushDataFromFile( arena, engine.assets.file, rawFile.location.offset, rawFile.location.size );
				if ( bytes )
				{
					// Arena pushes are contiguous, so this byte terminates the text as PushFile does
					PushZeroSize( arena, 1 );
					dataChunk = PushStruct( arena, DataChunk );
					dataChunk->bytes = bytes;
					dataChunk->size = rawFile.location.size;
				}
				break;
			}
		}
	}
	else
	{
		const FilePath filepath = MakePath( AssetDir, filename );
		dataChunk = PushFile( arena, filepath.str );
	}

	return dataChunk;
}



////////////////////////////////////////////////////////////////////////
// Asset descriptors and scene serialization

#if USE_DATA_BUILD
static AssetDescriptors GetAssetDescriptors(Engine &engine, Arena &arena)
{
	static Texture textureDescs[MAX_TEXTURES];
	u32 textureCount = 0;
	for (u16 i = 0; i < engine.gfx.textureCount; ++i) {
		const Texture &texture = engine.gfx.textures[i];
		if ( !texture.id ) { continue; }
		textureDescs[textureCount] = texture;
		if ( !( textureDescs[textureCount].flags & AssetFlag_Ghost ) ) {
			textureCount++;
		}
	}

	static Font fontDescs[MAX_FONTS];
	u32 fontCount = 0;
	for (u16 i = 0; i < engine.gfx.fontCount; ++i) {
		const Font &font = engine.gfx.fonts[i];
		if ( !font.id ) { continue; }
		fontDescs[fontCount] = font;
		if ( !( fontDescs[fontCount].flags & AssetFlag_Ghost ) ) {
			fontCount++;
		}
	}

	static Sprite spriteDescs[MAX_SPRITES];
	u32 spriteCount = 0;
	for (u16 i = 0; i < engine.scene.spriteCount; ++i) {
		const Sprite &sprite = engine.scene.sprites[i];
		if ( !sprite.id ) { continue; }
		spriteDescs[spriteCount++] = sprite;
	}

	static Material materialDescs[MAX_MATERIALS];
	u32 materialCount = 0;
	for (u16 i = 0; i < engine.gfx.materialCount; ++i) {
		const Material &material = engine.gfx.materials[i];
		if ( !material.id ) { continue; }
		materialDescs[materialCount] = material;
		if ( !( materialDescs[materialCount].flags & AssetFlag_Ghost ) ) {
			materialCount++;
		}
	}

	static ParticleEffect particleEffectDescs[MAX_PARTICLE_EFFECTS];
	u32 particleEffectCount = 0;
	for (u32 i = 0; i < engine.scene.particleEffectCount; ++i) {
		const ParticleEffect &desc = engine.scene.particleEffects[i];
		if ( !desc.id || IsBuiltin(desc.id) ) { continue; }
		particleEffectDescs[particleEffectCount++] = desc;
	}

	static EntityDesc entityDescs[MAX_ENTITIES];
	ComponentDescPool componentPool = { .arena = &arena };
	PropertyDescPool propertyPool = { .arena = &arena };

	u32 entityCount = 0;
	for (u16 i = 0; i < engine.scene.entityCount; ++i) {
		const Entity &entity = engine.scene.entities[i];
		if ( !entity.id ) { continue; }
		EntityDesc &desc = entityDescs[entityCount++];
		desc = GetEntityDesc(engine, entity.id);
		desc.components = GatherEntityComponentDescs(engine, entity.id, componentPool, propertyPool);
	}

	static PrefabDesc prefabDescs[MAX_PREFABS];
	u32 prefabCount = 0;
	for (u32 i = 0; i < engine.scene.prefabCount; ++i) {
		const Prefab &prefab = engine.scene.prefabs[i];
		if ( !prefab.id ) { continue; }
		prefabDescs[prefabCount++] = prefab;
	}

	static RoomDesc roomDescs[MAX_ROOMS];
	u32 roomCount = 0;
	for (u16 roomIndex = 0; roomIndex < engine.scene.roomCount; ++roomIndex) {
		const Room &room = engine.scene.rooms[roomIndex];
		if ( !room.id ) { continue; }
		RoomDesc &desc = roomDescs[roomCount++];
		desc = {};
		desc.id = room.id;
		desc.name = room.name;
		for (u32 l = 0; l < ARRAY_COUNT(room.layers); ++l) {
			const Layer &layer = room.layers[l];
			if (!layer.initialized) {
				continue;
			}
			LayerDesc &layerDesc = desc.layers[desc.layerCount++];
			layerDesc.id = layer.id;
			layerDesc.name = layer.name;
			layerDesc.isBase = layer.isBase;
			layerDesc.visible = layer.visible;
			layerDesc.isCollider = layer.isCollider;
			layerDesc.isBackground = layer.isBackground;
			layerDesc.tiles =(TileDesc*)(arena.base + arena.used);
			layerDesc.tileCount = 0;
			// Walking the layer bounds rather than the hash table keeps the tiles in the
			// same column-by-column order from one save to the next. Tiles are saved in world cells.
			const int2 localMin = layer.pos - room.origin;
			const i32 maxX = localMin.x + (i32)layer.size.x;
			const i32 maxY = localMin.y + (i32)layer.size.y;
			for (i32 x = localMin.x; x < maxX; ++x) {
				const CellChunk *chunk = nullptr;
				for (i32 y = localMin.y; y < maxY; ++y) {
					if (y == localMin.y || (y & (CELL_CHUNK_SIZE - 1)) == 0) {
						chunk = FindCellChunk(layer, int2{x, y});
					}
					if (!chunk) continue;
					// Both union members are u32, so one raw view gathers either
					const u32 collider = chunk->cells[x - chunk->x][y - chunk->y].collider;
					if (collider == 0) continue;
					TileDesc &tile = *PushStruct(arena, TileDesc);
					tile.x = (i16)(x + room.origin.x);
					tile.y = (i16)(y + room.origin.y);
					tile.collider = collider;
					layerDesc.tileCount++;
				}
			}
		}
	}

	static AudioClip audioClipDescs[MAX_AUDIO_CLIPS];
	u32 audioClipCount = 0;
	for (u16 i = 0; i < engine.audio.clipCount; ++i) {
		const AudioClip &desc = engine.audio.clips[i];
		if ( !desc.id ) { continue; }
		audioClipDescs[audioClipCount] = desc;
		if ( !( desc.flags & AssetFlag_Ghost ) ) {
			audioClipCount++;
		}
	}

	static MusicFile musicFileDescs[MAX_MUSIC_FILES];
	u32 musicFileCount = 0;
	for (u16 i = 0; i < engine.audio.musicFileCount; ++i) {
		const MusicFile &desc = engine.audio.musicFiles[i];
		if ( !desc.id ) { continue; }
		musicFileDescs[musicFileCount] = desc;
		if ( !( desc.flags & AssetFlag_Ghost ) ) {
			musicFileCount++;
		}
	}

	const SceneDesc sceneDesc = {
		.projectionType = engine.scene.projectionType,
		.ambientLight = engine.scene.ambientLight,
		.defaultRoomId = engine.scene.defaultRoomId,
	};

	const AssetDescriptors assetDescs = {
		.sceneDesc = sceneDesc,
		.shaderDescs = nullptr, // shaderSourceDescs,
		.shaderDescCount = 0, //ARRAY_COUNT(shaderSourceDescs),
		.textureDescs = textureDescs,
		.textureDescCount = textureCount,
		.fontDescs = fontDescs,
		.fontDescCount = fontCount,
		.spriteDescs = spriteDescs,
		.spriteDescCount = spriteCount,
		.materialDescs = materialDescs,
		.materialDescCount = materialCount,
		.particleEffectDescs = particleEffectDescs,
		.particleEffectDescCount = particleEffectCount,
		.entityDescs = entityDescs,
		.entityDescCount = entityCount,
		.prefabDescs = prefabDescs,
		.prefabDescCount = prefabCount,
		.roomDescs = roomDescs,
		.roomDescCount = roomCount,
		.audioClipDescs = audioClipDescs,
		.audioClipDescCount = audioClipCount,
		.musicFileDescs = musicFileDescs,
		.musicFileDescCount = musicFileCount,
		//.rawFileCount = rawFileCount,
	};

	return assetDescs;
}
#endif // USE_DATA_BUILD

// The data arena holds whatever the current scene was loaded from, so a load pushes the
// mark its assets start at and CleanScene pops back to it.
bool PushDataArenaState(Engine &engine)
{
	const bool ok = engine.dataArenaStateCount < ARRAY_COUNT(engine.dataArenaStates);
	if (ok)
	{
		engine.dataArenaStates[engine.dataArenaStateCount++] = DataArena;
	}
	return ok;
}

bool PopDataArenaState(Engine &engine)
{
	const bool ok = engine.dataArenaStateCount > 0;
	if (ok)
	{
		DataArena = engine.dataArenaStates[--engine.dataArenaStateCount];
	}
	return ok;
}


#if USE_DATA_BUILD
bool LoadSceneFromTxt(Engine &engine, const char *filepath)
{
	bool loaded = false;

	if ( PushDataArenaState(engine) )
	{
		Arena &dataArena = DataArena;
		AssetDescriptors assetDescriptors = ParseDescriptors(filepath, dataArena);
		loaded = assetDescriptors.valid;

		engine.scene.projectionType = assetDescriptors.sceneDesc.projectionType;
		engine.scene.ambientLight = assetDescriptors.sceneDesc.ambientLight;
		engine.scene.defaultRoomId = assetDescriptors.sceneDesc.defaultRoomId;

		// Textures
		for (u32 i = 0; i < assetDescriptors.textureDescCount; ++i)
		{
			CreateTexture(engine.gfx, assetDescriptors.textureDescs[i]);
		}

		// Fonts
		for (u32 i = 0; i < assetDescriptors.fontDescCount; ++i)
		{
			CreateFont(engine.gfx, assetDescriptors.fontDescs[i]);
		}

		// Materials
		for (u32 i = 0; i < assetDescriptors.materialDescCount; ++i)
		{
			CreateMaterial(engine.gfx, assetDescriptors.materialDescs[i]);
		}

		// Sprites (must be before entities and rooms, which refer to them by ID)
		for (u32 i = 0; i < assetDescriptors.spriteDescCount; ++i)
		{
			CreateSprite(engine, assetDescriptors.spriteDescs[i]);
		}

		// ParticleEffects
		for (u32 i = 0; i < assetDescriptors.particleEffectDescCount; ++i)
		{
			CreateParticleEffect(engine, assetDescriptors.particleEffectDescs[i]);
		}

		// Entities
		for (u32 i = 0; i < assetDescriptors.entityDescCount; ++i)
		{
			CreateEntity(engine, assetDescriptors.entityDescs[i]);
		}

		// Prefabs
		for (u32 i = 0; i < assetDescriptors.prefabDescCount; ++i)
		{
			CreatePrefab(engine, assetDescriptors.prefabDescs[i]);
		}

		// Rooms
		for (u32 i = 0; i < assetDescriptors.roomDescCount; ++i)
		{
			CreateRoom(engine, assetDescriptors.roomDescs[i]);
		}

		// Audio clips
		for (u32 i = 0; i < assetDescriptors.audioClipDescCount; ++i)
		{
			CreateAudioClip(engine.audio, assetDescriptors.audioClipDescs[i]);
		}

		// Music files
		for (u32 i = 0; i < assetDescriptors.musicFileDescCount; ++i)
		{
			CreateMusicFile(engine.audio, assetDescriptors.musicFileDescs[i]);
		}

		UploadMaterialData(engine.gfx);
	}

	return loaded;
}

static bool IsSceneFromBin(const Engine &engine)
{
	const bool fromBin = engine.assets.file.isOpen;
	return fromBin;
}

bool SaveSceneToTxt(Engine &engine, const char *filepath)
{
	const bool fromBin = IsSceneFromBin(engine);

	if ( fromBin )
	{
		LOG(Error, "Cannot save %s: the scene was loaded from a binary file, which lacks the REFLEX(Dev) fields such as filenames.\n", filepath);
	}
	else
	{
		Scratch scratch(MB(16)); // holds the tile lists of all rooms
		const AssetDescriptors assetDescs = GetAssetDescriptors(engine, scratch.arena);

		SaveAssetDescriptors(filepath, assetDescs);
	}

	return !fromBin;
}

void SaveSceneToBin(Engine &engine, const char *filepath)
{
	if ( IsSceneFromBin(engine) ) {
		LOG(Error, "Cannot save %s: the scene was loaded from a binary file, which lacks the REFLEX(Dev) fields such as filenames.\n", filepath);
		return;
	}

	CompileShaders();

	Scratch scratch(MB(16)); // holds the tile lists of all rooms
	AssetDescriptors assetDescs = GetAssetDescriptors(engine, scratch.arena);
	AddShaders(assetDescs);
	AddStringsRawFiles(assetDescs, scratch.arena);
	AddDefaultFont(assetDescs, scratch.arena);
	BuildAssets(assetDescs, filepath, scratch.arena);
}
#endif // USE_DATA_BUILD

void LoadSceneFromBin(Engine &engine)
{
	ASSERT(engine.assets.file.isOpen);

	if (PushDataArenaState(engine))
	{
		engine.scene.projectionType = engine.assets.scene.projectionType;
		engine.scene.ambientLight = engine.assets.scene.ambientLight;
		engine.scene.defaultRoomId = engine.assets.scene.defaultRoomId;

		// Textures
		for (u32 i = 0; i < engine.assets.header.imageCount; ++i)
		{
			CreateTexture(engine.gfx, engine.assets.images[i]);
		}

		// Fonts
		for (u32 i = 0; i < engine.assets.header.fontCount; ++i)
		{
			CreateFont(engine.gfx, engine.assets.fonts[i]);
		}

		// Materials
		for (u32 i = 0; i < engine.assets.header.materialCount; ++i)
		{
			CreateMaterial(engine.gfx, engine.assets.materials[i]);
		}

		// Sprites (must be before entities and rooms, which refer to them by ID)
		for (u32 i = 0; i < engine.assets.header.spriteCount; ++i)
		{
			CreateSprite(engine, engine.assets.sprites[i]);
		}

		// ParticleEffects
		for (u32 i = 0; i < engine.assets.header.particleEffectCount; ++i)
		{
			CreateParticleEffect(engine, engine.assets.particleEffects[i]);
		}

		// Entities
		for (u32 i = 0; i < engine.assets.header.entityCount; ++i)
		{
			CreateEntity(engine, *engine.assets.entities[i].desc);
		}

		// Prefabs
		for (u32 i = 0; i < engine.assets.header.prefabCount; ++i)
		{
			CreatePrefab(engine, *engine.assets.prefabs[i].desc);
		}

		// Rooms
		for (u32 i = 0; i < engine.assets.header.roomCount; ++i)
		{
			CreateRoom(engine, engine.assets.rooms[i]);
		}

		// Audio clips
		for (u32 i = 0; i < engine.assets.header.audioClipCount; ++i)
		{
			CreateAudioClip(engine.audio, engine.assets.audioClips[i]);
		}

		// Music files
		for (u32 i = 0; i < engine.assets.header.musicFileCount; ++i)
		{
			CreateMusicFile(engine.audio, engine.assets.musicFiles[i]);
		}

		UploadMaterialData(engine.gfx);
	}
}


#if USE_DATA_BUILD
void BuildAssetsFromTxt(Engine &engine, const char *inTxtFilepath, const char *outBinFilepath)
{
	CompileShaders();

	Arena scratch = MakeSubArena(DataArena, "Scratch - BuildAssetsFromTxt");
	AssetDescriptors assetDescriptors = ParseDescriptors(inTxtFilepath, scratch);
	AddShaders(assetDescriptors);
	AddStringsRawFiles(assetDescriptors, scratch);
	AddDefaultFont(assetDescriptors, scratch);
	BuildAssets(assetDescriptors, outBinFilepath, scratch);
}
#endif // USE_DATA_BUILD
