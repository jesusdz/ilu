/*
 * ilu_font.h
 * Author: Jesus Diaz Garcia
 *
 * Font atlases: TrueType fonts, a white pixel and RGBA images baked into a single RGBA atlas.
 * Font faces: glyph metrics sorted by codepoint, and UTF-8 text layout over them.
 */

#ifndef ILU_FONT_H
#define ILU_FONT_H

#ifndef ILU_GFX_H
#error "ilu_gfx.h needs to be defined before ilu_font.h"
#endif

#ifndef STB_RECT_PACK_IMPLEMENTATION
#error "stb_rect_pack.h implementation needs to be defined before ilu_font.h"
#endif

#ifndef STB_TRUETYPE_IMPLEMENTATION
#error "stb_truetype.h implementation needs to be defined before ilu_font.h"
#endif


////////////////////////////////////////////////////////////////////////
// Types

struct FontAtlas
{
	Image image; // Set by the caller once the pixels from FontAtlasEnd are uploaded
	uint2 size;
	float2 whitePixelUv;
};

struct Glyph
{
	u32 codepoint;
	float2 offset; // From the pen position on the baseline to the top-left corner of the quad
	float2 size;
	float2 uvPos;
	float2 uvSize;
	f32 advance;
};

struct FontFace
{
	Glyph *glyphs; // Sorted by codepoint
	u32 glyphCount;
	f32 ascent, descent, lineGap;
};

struct FontDesc
{
	const byte *ttfData;
	f32 emSize;
	u32 firstCodepoint; // Contiguous range [firstCodepoint, firstCodepoint + codepointCount) when codepoints is null
	const u32 *codepoints; // Sorted ascending
	u32 codepointCount;
	bool crisp; // Coverage snapped to 0 or 255, for pixel fonts baked at their design em size
};

struct FontAtlasBuilder
{
	FontAtlas *atlas;
	Arena *scratch;
	stbtt_pack_context pack;
	byte *coverage;
	rgba *pixels;
	bool valid;
};

struct FontGlyphQuad
{
	float2 pos;
	float2 size;
	float2 uvPos;
	float2 uvSize;
};

struct FontTextCursor
{
	const FontFace *font;
	const char *ptr;
	f32 x;
	f32 baseline;
};


////////////////////////////////////////////////////////////////////////
// Atlas building

bool FontAtlasBegin(FontAtlasBuilder &builder, FontAtlas &atlas, Arena &scratch, uint2 size)
{
	builder = {};
	builder.atlas = &atlas;
	builder.scratch = &scratch;

	const u32 pixelCount = size.x * size.y;
	builder.coverage = PushArray(scratch, byte, pixelCount);
	builder.pixels = PushArray(scratch, rgba, pixelCount);
	for (u32 i = 0; i < pixelCount; ++i) {
		builder.pixels[i] = rgba{255, 255, 255, 0};
	}

	const int padding = 1;
	if ( !stbtt_PackBegin(&builder.pack, builder.coverage, size.x, size.y, size.x, padding, nullptr) )
	{
		LOG(Error, "FontAtlasBegin: stbtt_PackBegin failed.\n");
		return false;
	}

	stbrp_rect whitePixelRect = { .w = 1, .h = 1 };
	stbtt_PackFontRangesPackRects(&builder.pack, &whitePixelRect, 1);
	ASSERT(whitePixelRect.was_packed);
	builder.pixels[size.x * whitePixelRect.y + whitePixelRect.x].a = 255;

	atlas = {};
	atlas.size = size;
	atlas.whitePixelUv = float2{ (whitePixelRect.x + 0.5f) / size.x, (whitePixelRect.y + 0.5f) / size.y };

	builder.valid = true;
	return true;
}

// Glyphs go to fontArena, which must outlive the font; the rest of the work uses the builder's scratch.
bool FontAtlasAddFont(FontAtlasBuilder &builder, Arena &fontArena, const FontDesc &desc, FontFace &font)
{
	font = {};
	if ( !builder.valid ) {
		return false;
	}

	stbtt_fontinfo info;
	const int fontIndex = 0;
	const int fontOffset = stbtt_GetFontOffsetForIndex(desc.ttfData, fontIndex);
	if ( !stbtt_InitFont(&info, desc.ttfData, fontOffset) )
	{
		LOG(Error, "FontAtlasAddFont: could not read the font data.\n");
		return false;
	}

	const f32 scale = stbtt_ScaleForMappingEmToPixels(&info, desc.emSize);
	int ascent, descent, lineGap;
	stbtt_GetFontVMetrics(&info, &ascent, &descent, &lineGap);
	font.ascent = ascent * scale;
	font.descent = descent * scale;
	font.lineGap = lineGap * scale;

	// Codepoints the font lacks are dropped, so text falls back to '?' instead of stb's placeholder box
	u32 *codepoints = PushArray(*builder.scratch, u32, desc.codepointCount);
	u32 count = 0;
	for (u32 i = 0; i < desc.codepointCount; ++i)
	{
		const u32 codepoint = desc.codepoints ? desc.codepoints[i] : desc.firstCodepoint + i;
		if ( stbtt_FindGlyphIndex(&info, codepoint) ) {
			codepoints[count++] = codepoint;
		} else {
			LOG(Debug, "FontAtlasAddFont: the font has no glyph for U+%04X\n", codepoint);
		}
	}

	stbtt_packedchar *packed = PushZeroArray(*builder.scratch, stbtt_packedchar, count);
	stbtt_pack_range packRange = {
		.font_size = STBTT_POINT_SIZE(desc.emSize),
		.array_of_unicode_codepoints = (int*)codepoints,
		.num_chars = (int)count,
		.chardata_for_range = packed,
	};
	if ( !stbtt_PackFontRanges(&builder.pack, desc.ttfData, fontIndex, &packRange, 1) )
	{
		LOG(Warning, "FontAtlasAddFont: some glyphs did not fit in the %ux%u atlas.\n", builder.atlas->size.x, builder.atlas->size.y);
	}

	const uint2 atlasSize = builder.atlas->size;
	font.glyphs = PushArray(fontArena, Glyph, count);
	font.glyphCount = count;

	for (u32 i = 0; i < count; ++i)
	{
		const stbtt_packedchar &pc = packed[i];
		const u32 codepoint = codepoints[i];
		ASSERT( i == 0 || codepoint > font.glyphs[i - 1].codepoint );

		const float2 size = { (f32)(pc.x1 - pc.x0), (f32)(pc.y1 - pc.y0) };
		font.glyphs[i] = {
			.codepoint = codepoint,
			.offset = { pc.xoff, pc.yoff },
			.size = size,
			.uvPos = { (f32)pc.x0 / atlasSize.x, (f32)pc.y0 / atlasSize.y },
			.uvSize = { size.x / atlasSize.x, size.y / atlasSize.y },
			.advance = pc.xadvance,
		};

		for (u32 y = pc.y0; y < pc.y1; ++y)
		{
			for (u32 x = pc.x0; x < pc.x1; ++x)
			{
				const u32 index = y * atlasSize.x + x;
				const byte coverage = builder.coverage[index];
				builder.pixels[index].a = desc.crisp ? ( coverage >= 128 ? 255 : 0 ) : coverage;
			}
		}
	}

	return true;
}

// The image's pixels are copied right away. Returns its top-left corner in the atlas.
int2 FontAtlasAddImage(FontAtlasBuilder &builder, const ImagePixels &image)
{
	if ( !builder.valid ) {
		return {};
	}

	stbrp_rect rect = { .w = image.width, .h = image.height };
	stbtt_PackFontRangesPackRects(&builder.pack, &rect, 1);
	ASSERT(rect.was_packed);

	const u32 atlasWidth = builder.atlas->size.x;
	const u32 pixelSize = 4;
	const u32 imageStride = image.width * pixelSize;
	for (u32 y = 0; y < (u32)image.height; ++y)
	{
		for (u32 x = 0; x < (u32)image.width; ++x)
		{
			const byte *src = image.pixels + y * imageStride + x * pixelSize;
			builder.pixels[atlasWidth * (rect.y + y) + rect.x + x] = rgba{ src[0], src[1], src[2], src[3] };
		}
	}

	return int2{ rect.x, rect.y };
}

// Returns the RGBA pixels, in the builder's scratch arena, to upload as atlas.image. Null pixels on failure.
ImagePixels FontAtlasEnd(FontAtlasBuilder &builder)
{
	if ( !builder.valid ) {
		return {};
	}

	stbtt_PackEnd(&builder.pack);

	const ImagePixels pixels = {
		.pixels = (byte*)builder.pixels,
		.width = (i32)builder.atlas->size.x,
		.height = (i32)builder.atlas->size.y,
		.channelCount = 4,
	};
	return pixels;
}


////////////////////////////////////////////////////////////////////////
// Text layout

const Glyph *FontFindGlyph(const FontFace &font, u32 codepoint)
{
	u32 lo = 0;
	u32 hi = font.glyphCount;
	while ( lo < hi )
	{
		const u32 mid = (lo + hi) / 2;
		const u32 midCodepoint = font.glyphs[mid].codepoint;
		if ( midCodepoint == codepoint ) {
			return &font.glyphs[mid];
		} else if ( midCodepoint < codepoint ) {
			lo = mid + 1;
		} else {
			hi = mid;
		}
	}
	return nullptr;
}

// Advances ptr past one UTF-8 sequence. Malformed bytes decode to U+FFFD one at a time.
u32 FontDecodeUtf8(const char *&ptr)
{
	const byte *s = (const byte*)ptr;
	u32 codepoint = 0xFFFD;
	u32 length = 1;

	if ( s[0] < 0x80 ) {
		codepoint = s[0];
	} else if ( (s[0] & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80 ) {
		codepoint = ((s[0] & 0x1F) << 6) | (s[1] & 0x3F);
		length = 2;
	} else if ( (s[0] & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 ) {
		codepoint = ((s[0] & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
		length = 3;
	} else if ( (s[0] & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80 ) {
		codepoint = ((s[0] & 0x07) << 18) | ((s[1] & 0x3F) << 12) | ((s[2] & 0x3F) << 6) | (s[3] & 0x3F);
		length = 4;
	}

	ptr += length;
	return codepoint;
}

// Codepoints the font lacks fall back to '?', or are skipped if it lacks that too.
static const Glyph *FontGlyphOrFallback(const FontFace &font, u32 codepoint)
{
	const Glyph *glyph = FontFindGlyph(font, codepoint);
	return glyph ? glyph : FontFindGlyph(font, '?');
}

f32 FontTextHeight(const FontFace &font)
{
	return font.ascent - font.descent;
}

// Width of the first maxBytes bytes of text, rounded per glyph like FontTextNext places them.
f32 FontTextWidth(const FontFace &font, const char *text, u32 maxBytes = U32_MAX)
{
	f32 width = 0.0f;
	const char *ptr = text;
	while ( *ptr && (u32)(ptr - text) < maxBytes )
	{
		const u32 codepoint = FontDecodeUtf8(ptr);
		if ( const Glyph *glyph = FontGlyphOrFallback(font, codepoint) ) {
			width = Round(width + glyph->advance);
		}
	}
	return width;
}

FontTextCursor FontTextBegin(const FontFace &font, const char *text, float2 topLeft)
{
	const FontTextCursor cursor = {
		.font = &font,
		.ptr = text,
		.x = topLeft.x,
		.baseline = Round(topLeft.y + font.ascent),
	};
	return cursor;
}

// Yields the next visible glyph's quad; glyphs without pixels (spaces) only move the pen.
bool FontTextNext(FontTextCursor &cursor, FontGlyphQuad &quad)
{
	while ( *cursor.ptr )
	{
		const u32 codepoint = FontDecodeUtf8(cursor.ptr);
		const Glyph *glyph = FontGlyphOrFallback(*cursor.font, codepoint);
		if ( !glyph ) {
			continue;
		}

		const float2 pen = { cursor.x, cursor.baseline };
		cursor.x = Round(cursor.x + glyph->advance);

		if ( glyph->size.x > 0.0f && glyph->size.y > 0.0f )
		{
			quad = {
				.pos = pen + glyph->offset,
				.size = glyph->size,
				.uvPos = glyph->uvPos,
				.uvSize = glyph->uvSize,
			};
			return true;
		}
	}
	return false;
}

#endif // ILU_FONT_H
