// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 krotname

#include "MarkdownTableCore.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace MarkdownTable
{
namespace
{
enum class Align
{
	None,
	Left,
	Center,
	Right
};

struct Row
{
	std::vector<std::string> cells;
	bool separator = false;
	std::size_t id = 0;
};

struct Table
{
	std::vector<Row> rows;
	std::vector<Align> alignments;
	std::size_t columns = 0;
	std::size_t separatorRow = static_cast<std::size_t>(-1);
	bool leadingPipe = true;
	bool trailingPipe = true;
};

struct FormatResult
{
	std::vector<std::string> lines;
	std::size_t targetRow = 0;
	std::size_t targetColumn = 0;
	std::size_t targetColumnOffset = 0;
};

struct DecimalOrder
{
	bool negative = false;
	std::string digits = "0";
};

struct DecimalNumber
{
	int sign = 0;
	DecimalOrder order;
	std::string digits;
};

struct SortKey
{
	bool numeric = false;
	DecimalNumber number;
	std::string foldedText;
	std::string text;
};

struct SortEntry
{
	Row row;
	SortKey key;
};

struct CodePointRange
{
	unsigned int first;
	unsigned int last;
};

const std::size_t hardWrapCellWidth = 26;
const std::size_t minimumAutoWrapCellWidth = 1;

std::size_t nextRowId(const Table &table);
std::size_t unwrapContinuationRows(Table &table, std::size_t originalTargetRow);

bool isSpace(unsigned char ch)
{
	return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

std::string trim(const std::string &value)
{
	std::size_t first = 0;
	while (first < value.size() && isSpace(static_cast<unsigned char>(value[first])))
		++first;

	std::size_t last = value.size();
	while (last > first && isSpace(static_cast<unsigned char>(value[last - 1])))
		--last;

	return value.substr(first, last - first);
}

std::string trimRange(const std::string &value, std::size_t first, std::size_t last)
{
	while (first < last && isSpace(static_cast<unsigned char>(value[first])))
		++first;
	while (last > first && isSpace(static_cast<unsigned char>(value[last - 1])))
		--last;
	return value.substr(first, last - first);
}

bool isEscaped(const std::string &line, std::size_t pos)
{
	std::size_t slashCount = 0;
	while (pos > slashCount && line[pos - slashCount - 1] == '\\')
		++slashCount;
	return (slashCount % 2) == 1;
}

bool endsWithUnescapedPipeTrimmed(const std::string &line)
{
	std::size_t last = line.size();
	while (last > 0 && isSpace(static_cast<unsigned char>(line[last - 1])))
		--last;
	return last > 0 && line[last - 1] == '|' && !isEscaped(line, last - 1);
}

bool startsWithUnescapedPipe(const std::string &line)
{
	std::size_t pos = 0;
	while (pos < line.size() && isSpace(static_cast<unsigned char>(line[pos])))
		++pos;
	return pos < line.size() && line[pos] == '|' && !isEscaped(line, pos);
}

std::vector<std::string> splitCells(const std::string &line)
{
	std::size_t first = 0;
	while (first < line.size() && isSpace(static_cast<unsigned char>(line[first])))
		++first;

	std::size_t last = line.size();
	while (last > first && isSpace(static_cast<unsigned char>(line[last - 1])))
		--last;

	if (first < last && line[first] == '|')
		++first;
	if (last > first && line[last - 1] == '|' && !isEscaped(line, last - 1))
		--last;

	std::vector<std::string> cells;
	cells.reserve(8);
	std::size_t start = first;
	for (std::size_t i = first; i < last; ++i)
	{
		if (line[i] == '|' && !isEscaped(line, i))
		{
			cells.push_back(trimRange(line, start, i));
			start = i + 1;
		}
	}
	cells.push_back(trimRange(line, start, last));
	return cells;
}

bool isSeparatorCell(const std::string &cell)
{
	const std::string value = trim(cell);
	if (value.empty())
		return false;

	bool hasDash = false;
	for (std::size_t i = 0; i < value.size(); ++i)
	{
		const char ch = value[i];
		if (ch == '-')
		{
			hasDash = true;
			continue;
		}
		if (ch == ':' || isSpace(static_cast<unsigned char>(ch)))
			continue;
		return false;
	}
	return hasDash;
}

bool isSeparatorRow(const Row &row)
{
	if (row.cells.empty())
		return false;
	for (std::size_t i = 0; i < row.cells.size(); ++i)
	{
		if (!isSeparatorCell(row.cells[i]))
			return false;
	}
	return true;
}

bool isShortSeparatorLine(const std::string &line)
{
	const std::string value = trim(line);
	if (value.empty() || value[0] != '|')
		return false;

	bool hasRule = false;
	for (std::size_t i = 1; i < value.size(); ++i)
	{
		const char ch = value[i];
		if (ch == '-' || ch == '=')
			hasRule = true;
		if (ch != '-' && ch != '=' && ch != '|' && ch != ':' && !isSpace(static_cast<unsigned char>(ch)))
			return false;
	}
	return hasRule;
}

Align parseAlignment(const std::string &cell)
{
	const std::string value = trim(cell);
	const bool left = !value.empty() && value[0] == ':';
	const bool right = !value.empty() && value[value.size() - 1] == ':';

	if (left && right)
		return Align::Center;
	if (left)
		return Align::Left;
	if (right)
		return Align::Right;
	return Align::None;
}

std::size_t tableRangeEnd(const std::vector<std::string> &lines, std::size_t firstRow, std::size_t separatorRow)
{
	const bool requireLeadingPipe = startsWithUnescapedPipe(lines[firstRow]) && startsWithUnescapedPipe(lines[separatorRow]);
	std::size_t lastRow = separatorRow;
	for (std::size_t row = separatorRow + 1; row < lines.size(); ++row)
	{
		if (!isPotentialTableLine(lines[row]))
			break;
		if (requireLeadingPipe && !startsWithUnescapedPipe(lines[row]))
			break;
		lastRow = row;
	}
	return lastRow;
}

Table parseTable(const std::vector<std::string> &lines, std::size_t firstRow, std::size_t lastRow)
{
	Table table;
	if (lines.empty() || firstRow >= lines.size() || lastRow < firstRow)
		return table;
	if (lastRow >= lines.size())
		lastRow = lines.size() - 1;

	const std::size_t rowCount = lastRow - firstRow + 1;
	table.rows.reserve(rowCount);
	std::size_t leadingPipeRows = 0;
	std::size_t trailingPipeRows = 0;
	for (std::size_t rowOffset = 0; rowOffset < rowCount; ++rowOffset)
	{
		const std::string &line = lines[firstRow + rowOffset];
		Row row;
		row.id = rowOffset;
		row.cells = splitCells(line);
		table.columns = (std::max)(table.columns, row.cells.size());
		table.rows.push_back(std::move(row));
		if (startsWithUnescapedPipe(line))
			++leadingPipeRows;
		if (endsWithUnescapedPipeTrimmed(line))
			++trailingPipeRows;
	}

	if (rowCount > 0)
	{
		table.leadingPipe = leadingPipeRows * 2 >= rowCount;
		table.trailingPipe = trailingPipeRows * 2 >= rowCount;
	}

	// The scan starts at the second row: a table range always pairs a header with the separator
	// directly below it, so a header made of dashes such as "| --- | --- |" must stay a header
	// instead of being mistaken for the separator and rejecting the whole table.
	for (std::size_t i = 1; i < table.rows.size(); ++i)
	{
		if (isSeparatorRow(table.rows[i]) || (i == 1 && isShortSeparatorLine(lines[firstRow + i])))
		{
			table.separatorRow = i;
			table.rows[i].separator = true;
			break;
		}
	}

	if (table.columns == 0)
		table.columns = 1;

	for (std::size_t i = 0; i < table.rows.size(); ++i)
	{
		while (table.rows[i].cells.size() < table.columns)
			table.rows[i].cells.push_back(std::string());
	}

	table.alignments.assign(table.columns, Align::None);
	if (table.separatorRow != static_cast<std::size_t>(-1))
	{
		const Row &separator = table.rows[table.separatorRow];
		for (std::size_t i = 0; i < table.columns; ++i)
			table.alignments[i] = parseAlignment(separator.cells[i]);
	}

	return table;
}

bool isMarkdownTable(const Table &table)
{
	return table.separatorRow != static_cast<std::size_t>(-1) && table.separatorRow > 0;
}

bool isUtf8Continuation(unsigned char ch);
unsigned int readUtf8CodePoint(const std::string &value, std::size_t &offset);

bool isWideCodePoint(unsigned int cp)
{
	return cp == 0x2329 || cp == 0x232A ||
		(cp >= 0x1100 && cp <= 0x115F) ||
		(cp >= 0x2E80 && cp <= 0xA4CF && cp != 0x303F) ||
		(cp >= 0xAC00 && cp <= 0xD7A3) ||
		(cp >= 0xF900 && cp <= 0xFAFF) ||
		(cp >= 0xFE10 && cp <= 0xFE19) ||
		(cp >= 0xFE30 && cp <= 0xFE6F) ||
		(cp >= 0xFF00 && cp <= 0xFF60) ||
		(cp >= 0xFFE0 && cp <= 0xFFE6) ||
		(cp >= 0x20000 && cp <= 0x3FFFD);
}

bool isEmojiPresentationCodePoint(unsigned int cp)
{
	return (cp >= 0x1F000 && cp <= 0x1FAFF) ||
		(cp >= 0x231A && cp <= 0x231B) ||
		(cp >= 0x23E9 && cp <= 0x23EC) ||
		cp == 0x23F0 || cp == 0x23F3 ||
		(cp >= 0x25FD && cp <= 0x25FE) ||
		(cp >= 0x2614 && cp <= 0x2615) ||
		(cp >= 0x2648 && cp <= 0x2653) ||
		cp == 0x267F || cp == 0x2693 || cp == 0x26A1 ||
		(cp >= 0x26AA && cp <= 0x26AB) ||
		(cp >= 0x26BD && cp <= 0x26BE) ||
		(cp >= 0x26C4 && cp <= 0x26C5) ||
		cp == 0x26CE || cp == 0x26D4 || cp == 0x26EA ||
		(cp >= 0x26F2 && cp <= 0x26F3) ||
		cp == 0x26F5 || cp == 0x26FA || cp == 0x26FD ||
		cp == 0x2705 || (cp >= 0x270A && cp <= 0x270B) ||
		cp == 0x2728 || cp == 0x274C || cp == 0x274E ||
		(cp >= 0x2753 && cp <= 0x2755) ||
		cp == 0x2757 || (cp >= 0x2795 && cp <= 0x2797) ||
		cp == 0x27B0 || cp == 0x27BF ||
		(cp >= 0x2B1B && cp <= 0x2B1C) ||
		cp == 0x2B50 || cp == 0x2B55 ||
		cp == 0x3030 || cp == 0x303D || cp == 0x3297 || cp == 0x3299;
}

bool isEmojiVariationBase(unsigned int cp)
{
	return isEmojiPresentationCodePoint(cp) ||
		cp == 0x00A9 || cp == 0x00AE || cp == 0x203C || cp == 0x2049 ||
		cp == 0x2122 || cp == 0x2139 ||
		(cp >= 0x2194 && cp <= 0x2199) ||
		(cp >= 0x21A9 && cp <= 0x21AA) ||
		cp == 0x2328 || cp == 0x23CF ||
		(cp >= 0x23ED && cp <= 0x23EF) ||
		(cp >= 0x23F1 && cp <= 0x23F2) ||
		(cp >= 0x23F8 && cp <= 0x23FA) ||
		cp == 0x24C2 || (cp >= 0x25AA && cp <= 0x25AB) ||
		cp == 0x25B6 || cp == 0x25C0 ||
		(cp >= 0x25FB && cp <= 0x25FE) ||
		(cp >= 0x2600 && cp <= 0x27BF) ||
		(cp >= 0x2934 && cp <= 0x2935) ||
		(cp >= 0x2B05 && cp <= 0x2B07) ||
		(cp >= 0x2B1B && cp <= 0x2B1C) ||
		cp == 0x2B50 || cp == 0x2B55 ||
		cp == 0x3030 || cp == 0x303D || cp == 0x3297 || cp == 0x3299;
}

bool isVariationSelector(unsigned int cp)
{
	return (cp >= 0xFE00 && cp <= 0xFE0F) || (cp >= 0xE0100 && cp <= 0xE01EF);
}

bool isEmojiModifier(unsigned int cp)
{
	return cp >= 0x1F3FB && cp <= 0x1F3FF;
}

bool isEmojiTag(unsigned int cp)
{
	return cp >= 0xE0020 && cp <= 0xE007F;
}

bool isRegionalIndicator(unsigned int cp)
{
	return cp >= 0x1F1E6 && cp <= 0x1F1FF;
}

bool isKeycapBase(unsigned int cp)
{
	return cp == '#' || cp == '*' || (cp >= '0' && cp <= '9');
}

bool inCodePointRanges(unsigned int cp, const CodePointRange *ranges, std::size_t count)
{
	for (std::size_t i = 0; i < count; ++i)
	{
		if (cp < ranges[i].first)
			return false;
		if (cp <= ranges[i].last)
			return true;
	}
	return false;
}

bool isCombiningCodePoint(unsigned int cp)
{
	static const CodePointRange ranges[] =
	{
		{0x0300, 0x036F}, {0x0483, 0x0489}, {0x0591, 0x05BD}, {0x05BF, 0x05BF},
		{0x05C1, 0x05C2}, {0x05C4, 0x05C5}, {0x05C7, 0x05C7}, {0x0610, 0x061A},
		{0x064B, 0x065F}, {0x0670, 0x0670}, {0x06D6, 0x06DC}, {0x06DF, 0x06E4},
		{0x06E7, 0x06E8}, {0x06EA, 0x06ED}, {0x0711, 0x0711}, {0x0730, 0x074A},
		{0x07A6, 0x07B0}, {0x07EB, 0x07F3}, {0x0816, 0x0819}, {0x081B, 0x0823},
		{0x0825, 0x0827}, {0x0829, 0x082D}, {0x0859, 0x085B}, {0x08D3, 0x08E1},
		{0x08E3, 0x0903}, {0x093A, 0x093C}, {0x093E, 0x094F}, {0x0951, 0x0957},
		{0x0962, 0x0963}, {0x0981, 0x0983}, {0x09BC, 0x09BC}, {0x09BE, 0x09C4},
		{0x09C7, 0x09C8}, {0x09CB, 0x09CD}, {0x09D7, 0x09D7}, {0x09E2, 0x09E3},
		{0x0A01, 0x0A03}, {0x0A3C, 0x0A3C}, {0x0A3E, 0x0A42}, {0x0A47, 0x0A48},
		{0x0A4B, 0x0A4D}, {0x0A51, 0x0A51}, {0x0A70, 0x0A71}, {0x0A75, 0x0A75},
		{0x0A81, 0x0A83}, {0x0ABC, 0x0ABC}, {0x0ABE, 0x0AC5}, {0x0AC7, 0x0AC9},
		{0x0ACB, 0x0ACD}, {0x0AE2, 0x0AE3}, {0x0B01, 0x0B03}, {0x0B3C, 0x0B3C},
		{0x0B3E, 0x0B44}, {0x0B47, 0x0B48}, {0x0B4B, 0x0B4D}, {0x0B56, 0x0B57},
		{0x0B62, 0x0B63}, {0x0B82, 0x0B82}, {0x0BBE, 0x0BC2}, {0x0BC6, 0x0BC8},
		{0x0BCA, 0x0BCD}, {0x0BD7, 0x0BD7}, {0x0C00, 0x0C04}, {0x0C3E, 0x0C44},
		{0x0C46, 0x0C48}, {0x0C4A, 0x0C4D}, {0x0C55, 0x0C56}, {0x0C62, 0x0C63},
		{0x0C81, 0x0C83}, {0x0CBC, 0x0CBC}, {0x0CBE, 0x0CC4}, {0x0CC6, 0x0CC8},
		{0x0CCA, 0x0CCD}, {0x0CD5, 0x0CD6}, {0x0CE2, 0x0CE3}, {0x0D00, 0x0D03},
		{0x0D3B, 0x0D3C}, {0x0D3E, 0x0D44}, {0x0D46, 0x0D48}, {0x0D4A, 0x0D4D},
		{0x0D57, 0x0D57}, {0x0D62, 0x0D63}, {0x0D82, 0x0D83}, {0x0DCA, 0x0DCA},
		{0x0DCF, 0x0DD4}, {0x0DD6, 0x0DD6}, {0x0DD8, 0x0DDF}, {0x0DF2, 0x0DF3},
		{0x0E31, 0x0E31}, {0x0E34, 0x0E3A}, {0x0E47, 0x0E4E}, {0x0EB1, 0x0EB1},
		{0x0EB4, 0x0EBC}, {0x0EC8, 0x0ECD}, {0x0F18, 0x0F19}, {0x0F35, 0x0F35},
		{0x0F37, 0x0F37}, {0x0F39, 0x0F39}, {0x0F3E, 0x0F3F}, {0x0F71, 0x0F84},
		{0x0F86, 0x0F87}, {0x0F8D, 0x0F97}, {0x0F99, 0x0FBC}, {0x0FC6, 0x0FC6},
		{0x102B, 0x103E}, {0x1056, 0x1059}, {0x105E, 0x1060}, {0x1062, 0x1064},
		{0x1067, 0x106D}, {0x1071, 0x1074}, {0x1082, 0x108D}, {0x108F, 0x108F},
		{0x109A, 0x109D}, {0x135D, 0x135F}, {0x1712, 0x1715}, {0x1732, 0x1734},
		{0x1752, 0x1753}, {0x1772, 0x1773}, {0x17B4, 0x17D3}, {0x17DD, 0x17DD},
		{0x180B, 0x180D}, {0x1885, 0x1886}, {0x18A9, 0x18A9}, {0x1920, 0x192B},
		{0x1930, 0x193B}, {0x1A17, 0x1A1B}, {0x1A55, 0x1A5E}, {0x1A60, 0x1A7C},
		{0x1A7F, 0x1A7F}, {0x1AB0, 0x1ACE}, {0x1B00, 0x1B04}, {0x1B34, 0x1B44},
		{0x1B6B, 0x1B73}, {0x1B80, 0x1B82}, {0x1BA1, 0x1BAD}, {0x1BE6, 0x1BF3},
		{0x1C24, 0x1C37}, {0x1CD0, 0x1CD2}, {0x1CD4, 0x1CE8}, {0x1CED, 0x1CED},
		{0x1CF4, 0x1CF4}, {0x1CF7, 0x1CF9}, {0x1DC0, 0x1DFF}, {0x20D0, 0x20FF},
		{0x2CEF, 0x2CF1}, {0x2D7F, 0x2D7F}, {0x2DE0, 0x2DFF}, {0x302A, 0x302F},
		{0x3099, 0x309A}, {0xA66F, 0xA672}, {0xA674, 0xA67D}, {0xA69E, 0xA69F},
		{0xA6F0, 0xA6F1}, {0xA802, 0xA802}, {0xA806, 0xA806}, {0xA80B, 0xA80B},
		{0xA823, 0xA827}, {0xA880, 0xA881}, {0xA8B4, 0xA8C5}, {0xA8E0, 0xA8F1},
		{0xA926, 0xA92D}, {0xA947, 0xA953}, {0xA980, 0xA983}, {0xA9B3, 0xA9C0},
		{0xA9E5, 0xA9E5}, {0xAA29, 0xAA36}, {0xAA43, 0xAA43}, {0xAA4C, 0xAA4D},
		{0xAA7B, 0xAA7D}, {0xAAB0, 0xAAB0}, {0xAAB2, 0xAAB4}, {0xAAB7, 0xAAB8},
		{0xAABE, 0xAABF}, {0xAAC1, 0xAAC1}, {0xAAEB, 0xAAEF}, {0xAAF5, 0xAAF6},
		{0xABE3, 0xABEA}, {0xABEC, 0xABED}, {0xFB1E, 0xFB1E}, {0xFE00, 0xFE0F},
		{0xFE20, 0xFE2F}, {0x101FD, 0x101FD}, {0x102E0, 0x102E0}, {0x10376, 0x1037A},
		{0x10A01, 0x10A03}, {0x10A05, 0x10A06}, {0x10A0C, 0x10A0F}, {0x10A38, 0x10A3A},
		{0x10A3F, 0x10A3F}, {0x10AE5, 0x10AE6}, {0x10D24, 0x10D27}, {0x10EAB, 0x10EAC},
		{0x10F46, 0x10F50}, {0x11000, 0x11002}, {0x11038, 0x11046}, {0x11070, 0x11070},
		{0x11073, 0x11074}, {0x1107F, 0x11082}, {0x110B0, 0x110BA}, {0x11100, 0x11102},
		{0x11127, 0x11134}, {0x11145, 0x11146}, {0x11173, 0x11173}, {0x11180, 0x11182},
		{0x111B3, 0x111C0}, {0x111C9, 0x111CC}, {0x1122C, 0x11237}, {0x1123E, 0x1123E},
		{0x112DF, 0x112EA}, {0x11300, 0x11303}, {0x1133B, 0x1133C}, {0x1133E, 0x11344},
		{0x11347, 0x11348}, {0x1134B, 0x1134D}, {0x11357, 0x11357}, {0x11362, 0x11363},
		{0x11366, 0x1136C}, {0x11370, 0x11374}, {0x11435, 0x11446}, {0x1145E, 0x1145E},
		{0x114B0, 0x114C3}, {0x115AF, 0x115B5}, {0x115B8, 0x115C0}, {0x11630, 0x11640},
		{0x116AB, 0x116B7}, {0x1171D, 0x1172B}, {0x1182C, 0x1183A}, {0x11930, 0x11935},
		{0x11937, 0x11938}, {0x1193B, 0x1193E}, {0x11940, 0x11940}, {0x11942, 0x11943},
		{0x119D1, 0x119D7}, {0x119DA, 0x119E0}, {0x119E4, 0x119E4}, {0x11A01, 0x11A0A},
		{0x11A33, 0x11A39}, {0x11A3B, 0x11A3E}, {0x11A47, 0x11A47}, {0x11A51, 0x11A5B},
		{0x11A8A, 0x11A99}, {0x11C2F, 0x11C36}, {0x11C38, 0x11C3F}, {0x11C92, 0x11CA7},
		{0x11CA9, 0x11CB6}, {0x11D31, 0x11D36}, {0x11D3A, 0x11D3A}, {0x11D3C, 0x11D3D},
		{0x11D3F, 0x11D45}, {0x11D47, 0x11D47}, {0x11D8A, 0x11D8E}, {0x11D90, 0x11D91},
		{0x11D93, 0x11D97}, {0x11EF3, 0x11EF6}, {0x16AF0, 0x16AF4}, {0x16B30, 0x16B36},
		{0x16F4F, 0x16F4F}, {0x16F51, 0x16F87}, {0x16F8F, 0x16F92}, {0x16FE4, 0x16FE4},
		{0x1BC9D, 0x1BC9E}, {0x1D165, 0x1D169}, {0x1D16D, 0x1D172}, {0x1D17B, 0x1D182},
		{0x1D185, 0x1D18B}, {0x1D1AA, 0x1D1AD}, {0x1D242, 0x1D244}, {0x1DA00, 0x1DA36},
		{0x1DA3B, 0x1DA6C}, {0x1DA75, 0x1DA75}, {0x1DA84, 0x1DA84}, {0x1DA9B, 0x1DA9F},
		{0x1DAA1, 0x1DAAF}, {0x1E000, 0x1E006}, {0x1E008, 0x1E018}, {0x1E01B, 0x1E021},
		{0x1E023, 0x1E024}, {0x1E026, 0x1E02A}, {0x1E130, 0x1E136}, {0x1E2EC, 0x1E2EF},
		{0x1E8D0, 0x1E8D6}, {0x1E944, 0x1E94A}, {0xE0100, 0xE01EF}
	};
	return inCodePointRanges(cp, ranges, sizeof(ranges) / sizeof(ranges[0]));
}

bool isFormatCodePoint(unsigned int cp)
{
	return cp == 0x00AD || cp == 0x061C || cp == 0x180E ||
		(cp >= 0x200B && cp <= 0x200F) ||
		(cp >= 0x202A && cp <= 0x202E) ||
		(cp >= 0x2060 && cp <= 0x206F) ||
		cp == 0xFEFF ||
		(cp >= 0xFFF9 && cp <= 0xFFFB) ||
		cp == 0x110BD || cp == 0x110CD ||
		(cp >= 0xE0000 && cp <= 0xE007F);
}

bool isZeroWidthCodePoint(unsigned int cp)
{
	return cp == 0 ||
		cp == 0x200C || cp == 0x200D ||
		cp == 0x20E3 ||
		isFormatCodePoint(cp) ||
		isCombiningCodePoint(cp) ||
		isVariationSelector(cp) ||
		isEmojiModifier(cp) ||
		isEmojiTag(cp);
}

std::size_t codePointDisplayWidth(unsigned int cp)
{
	if (isZeroWidthCodePoint(cp))
		return 0;
	if (cp < 0x1100)
		return 1;
	return isWideCodePoint(cp) || isEmojiPresentationCodePoint(cp) ? 2 : 1;
}

std::size_t skipClusterModifiers(const std::string &text, std::size_t offset, unsigned int baseCodePoint, std::size_t &clusterWidth)
{
	while (offset < text.size())
	{
		std::size_t nextOffset = offset;
		const unsigned int cp = readUtf8CodePoint(text, nextOffset);
		if (!isVariationSelector(cp) && !isCombiningCodePoint(cp) && !isEmojiModifier(cp) && !isEmojiTag(cp))
			break;
		if (cp == 0xFE0F && isEmojiVariationBase(baseCodePoint))
			clusterWidth = (std::max)(clusterWidth, static_cast<std::size_t>(2));
		offset = nextOffset;
	}
	return offset;
}

std::size_t skipKeycapCluster(const std::string &text, std::size_t offset)
{
	std::size_t next = offset;
	while (next < text.size())
	{
		std::size_t after = next;
		const unsigned int cp = readUtf8CodePoint(text, after);
		if (!isVariationSelector(cp))
			break;
		next = after;
	}

	if (next < text.size())
	{
		std::size_t after = next;
		const unsigned int cp = readUtf8CodePoint(text, after);
		if (cp == 0x20E3)
			return after;
	}
	return static_cast<std::size_t>(-1);
}

std::size_t displayWidth(const std::string &text)
{
	std::size_t width = 0;
	for (std::size_t offset = 0; offset < text.size();)
	{
		const unsigned int cp = readUtf8CodePoint(text, offset);

		if (isZeroWidthCodePoint(cp))
			continue;

		if (isKeycapBase(cp))
		{
			const std::size_t keycapEnd = skipKeycapCluster(text, offset);
			if (keycapEnd != static_cast<std::size_t>(-1))
			{
				width += 2;
				offset = keycapEnd;
				continue;
			}
		}

		if (isRegionalIndicator(cp) && offset < text.size())
		{
			std::size_t nextOffset = offset;
			const unsigned int next = readUtf8CodePoint(text, nextOffset);
			if (isRegionalIndicator(next))
			{
				width += 2;
				offset = nextOffset;
				continue;
			}
		}

		std::size_t clusterWidth = codePointDisplayWidth(cp);
		offset = skipClusterModifiers(text, offset, cp, clusterWidth);
		bool joined = false;
		while (offset < text.size())
		{
			std::size_t joinerOffset = offset;
			const unsigned int joiner = readUtf8CodePoint(text, joinerOffset);
			if (joiner != 0x200D)
				break;

			joined = true;
			offset = joinerOffset;
			if (offset >= text.size())
				break;

			const unsigned int joinedCp = readUtf8CodePoint(text, offset);
			clusterWidth = (std::max)(clusterWidth, codePointDisplayWidth(joinedCp));
			offset = skipClusterModifiers(text, offset, joinedCp, clusterWidth);
		}

		width += joined && clusterWidth > 0 ? (std::max)(clusterWidth, static_cast<std::size_t>(2)) : clusterWidth;
	}
	return width;
}

std::size_t nextUtf8Offset(const std::string &text, std::size_t offset)
{
	readUtf8CodePoint(text, offset);
	return offset;
}

std::size_t nextDisplayClusterOffset(const std::string &text, std::size_t offset)
{
	const unsigned int baseCodePoint = readUtf8CodePoint(text, offset);

	if (isKeycapBase(baseCodePoint))
	{
		const std::size_t keycapEnd = skipKeycapCluster(text, offset);
		if (keycapEnd != static_cast<std::size_t>(-1))
			return keycapEnd;
	}

	if (isRegionalIndicator(baseCodePoint) && offset < text.size())
	{
		std::size_t nextOffset = offset;
		const unsigned int nextCodePoint = readUtf8CodePoint(text, nextOffset);
		if (isRegionalIndicator(nextCodePoint))
			return nextOffset;
	}

	std::size_t ignoredWidth = codePointDisplayWidth(baseCodePoint);
	offset = skipClusterModifiers(text, offset, baseCodePoint, ignoredWidth);
	while (offset < text.size())
	{
		std::size_t joinerOffset = offset;
		if (readUtf8CodePoint(text, joinerOffset) != 0x200D)
			break;

		offset = joinerOffset;
		if (offset >= text.size())
			break;
		const unsigned int joinedCodePoint = readUtf8CodePoint(text, offset);
		offset = skipClusterModifiers(text, offset, joinedCodePoint, ignoredWidth);
	}
	return offset;
}

bool startsMarkdownLinkAt(const std::string &text, std::size_t offset)
{
	if (offset >= text.size() || text[offset] != '[')
		return false;

	std::size_t closeBracket = offset + 1;
	while (closeBracket < text.size())
	{
		if (text[closeBracket] == ']' && !isEscaped(text, closeBracket))
			break;
		closeBracket = nextUtf8Offset(text, closeBracket);
	}
	return closeBracket + 1 < text.size() && text[closeBracket + 1] == '(';
}

std::size_t markdownLinkEnd(const std::string &text, std::size_t offset)
{
	std::size_t closeBracket = offset + 1;
	while (closeBracket < text.size())
	{
		if (text[closeBracket] == ']' && !isEscaped(text, closeBracket))
			break;
		closeBracket = nextUtf8Offset(text, closeBracket);
	}
	if (closeBracket + 1 >= text.size() || text[closeBracket + 1] != '(')
		return offset + 1;

	std::size_t pos = closeBracket + 2;
	int depth = 1;
	while (pos < text.size())
	{
		if (text[pos] == '(' && !isEscaped(text, pos))
			++depth;
		else if (text[pos] == ')' && !isEscaped(text, pos))
		{
			--depth;
			if (depth == 0)
				return pos + 1;
		}
		pos = nextUtf8Offset(text, pos);
	}
	return offset + 1;
}

std::size_t markdownCodeSpanEnd(const std::string &text, std::size_t offset)
{
	if (offset >= text.size() || text[offset] != '`')
		return offset + 1;

	std::size_t tickCount = 0;
	while (offset + tickCount < text.size() && text[offset + tickCount] == '`')
		++tickCount;

	std::size_t pos = offset + tickCount;
	while (pos < text.size())
	{
		if (text[pos] == '`')
		{
			std::size_t closingTicks = 0;
			while (pos + closingTicks < text.size() && text[pos + closingTicks] == '`')
				++closingTicks;
			if (closingTicks == tickCount)
				return pos + closingTicks;
			pos += closingTicks;
		}
		else
		{
			pos = nextUtf8Offset(text, pos);
		}
	}
	return offset + tickCount;
}

std::size_t longTokenChunkEnd(const std::string &token, std::size_t offset, std::size_t width)
{
	const std::size_t targetWidth = (std::max)(static_cast<std::size_t>(1), width);
	std::size_t end = offset;
	std::size_t chunkWidth = 0;
	while (end < token.size())
	{
		const std::size_t before = end;
		const std::size_t after = nextDisplayClusterOffset(token, before);
		const std::size_t clusterWidth = displayWidth(token.substr(before, after - before));
		if (before > offset && chunkWidth + clusterWidth > targetWidth)
			return before;
		chunkWidth += clusterWidth;
		end = after;
		if (chunkWidth >= targetWidth)
			return end;
	}
	return end > offset ? end : nextDisplayClusterOffset(token, offset);
}

void appendWrappedToken(std::vector<std::string> &segments, std::string &current, const std::string &token, std::size_t width)
{
	const std::size_t tokenWidth = displayWidth(token);
	const std::size_t currentWidth = displayWidth(current);
	const std::size_t candidateWidth = current.empty() ? tokenWidth : currentWidth + 1 + tokenWidth;
	if (tokenWidth <= width)
	{
		if (!current.empty() && candidateWidth > width)
		{
			segments.push_back(current);
			current.clear();
		}
		if (!current.empty())
			current.push_back(' ');
		current += token;
		return;
	}

	if (!current.empty())
	{
		segments.push_back(current);
		current.clear();
	}

	std::size_t offset = 0;
	while (offset < token.size())
	{
		const std::size_t end = longTokenChunkEnd(token, offset, width);
		const std::string chunk = token.substr(offset, end - offset);
		if (end < token.size())
		{
			segments.push_back(chunk);
		}
		else
		{
			current = chunk;
		}
		offset = end;
	}
}

std::vector<std::string> wrapCellSegments(const std::string &cell, std::size_t width)
{
	const std::string value = trim(cell);
	if (value.empty())
		return { "" };

	std::vector<std::string> segments;
	std::string current;
	std::size_t offset = 0;
	while (offset < value.size())
	{
		while (offset < value.size() && isSpace(static_cast<unsigned char>(value[offset])))
			++offset;
		if (offset >= value.size())
			break;

		std::size_t end = offset;
		if (value[offset] == '`')
		{
			end = markdownCodeSpanEnd(value, offset);
		}
		else if (startsMarkdownLinkAt(value, offset))
		{
			end = markdownLinkEnd(value, offset);
		}
		else
		{
			while (end < value.size() && !isSpace(static_cast<unsigned char>(value[end])))
				end = nextUtf8Offset(value, end);
		}

		appendWrappedToken(segments, current, value.substr(offset, end - offset), width);
		offset = end;
	}

	if (!current.empty())
		segments.push_back(current);
	if (segments.empty())
		segments.push_back("");
	return segments;
}

std::size_t wrapLongCells(Table &table, std::size_t originalTargetRow)
{
	if (table.separatorRow == static_cast<std::size_t>(-1))
		return originalTargetRow;

	std::vector<Row> wrappedRows;
	wrappedRows.reserve(table.rows.size());
	std::size_t wrappedTargetRow = originalTargetRow;
	std::size_t nextId = nextRowId(table);

	for (std::size_t rowIndex = 0; rowIndex < table.rows.size(); ++rowIndex)
	{
		const Row &row = table.rows[rowIndex];
		if (row.separator || rowIndex <= table.separatorRow)
		{
			if (rowIndex == originalTargetRow)
				wrappedTargetRow = wrappedRows.size();
			wrappedRows.push_back(row);
			continue;
		}

		std::vector<std::vector<std::string>> cellSegments;
		cellSegments.reserve(table.columns);
		std::size_t segmentCount = 1;
		for (std::size_t column = 0; column < table.columns; ++column)
		{
			cellSegments.push_back(wrapCellSegments(row.cells[column], hardWrapCellWidth));
			segmentCount = (std::max)(segmentCount, cellSegments.back().size());
		}

		if (rowIndex == originalTargetRow)
			wrappedTargetRow = wrappedRows.size();

		for (std::size_t segmentIndex = 0; segmentIndex < segmentCount; ++segmentIndex)
		{
			Row wrapped;
			wrapped.id = segmentIndex == 0 ? row.id : nextId++;
			wrapped.cells.reserve(table.columns);
			for (std::size_t column = 0; column < table.columns; ++column)
			{
				const std::vector<std::string> &segments = cellSegments[column];
				wrapped.cells.push_back(segmentIndex < segments.size() ? segments[segmentIndex] : "");
			}
			wrappedRows.push_back(std::move(wrapped));
		}
	}

	table.rows = std::move(wrappedRows);
	return wrappedTargetRow;
}

std::vector<std::size_t> naturalColumnWidths(const Table &table)
{
	std::vector<std::size_t> widths(table.columns, 3);
	for (std::size_t rowIndex = 0; rowIndex < table.rows.size(); ++rowIndex)
	{
		const Row &row = table.rows[rowIndex];
		if (row.separator)
			continue;

		for (std::size_t column = 0; column < table.columns; ++column)
			widths[column] = (std::max)(widths[column], displayWidth(row.cells[column]));
	}
	return widths;
}

std::vector<std::size_t> currentColumnWidths(const Table &table)
{
	std::vector<std::size_t> widths(table.columns, 1);
	for (std::size_t rowIndex = 0; rowIndex < table.rows.size(); ++rowIndex)
	{
		const Row &row = table.rows[rowIndex];
		for (std::size_t column = 0; column < table.columns && column < row.cells.size(); ++column)
			widths[column] = (std::max)(widths[column], displayWidth(row.cells[column]));
	}
	return widths;
}

std::vector<std::size_t> headerColumnWidths(const Table &table)
{
	std::vector<std::size_t> widths(table.columns, 3);
	const std::size_t headerEnd = table.separatorRow == static_cast<std::size_t>(-1)
		? table.rows.size()
		: table.separatorRow;
	for (std::size_t rowIndex = 0; rowIndex < headerEnd && rowIndex < table.rows.size(); ++rowIndex)
	{
		const Row &row = table.rows[rowIndex];
		for (std::size_t column = 0; column < table.columns; ++column)
			widths[column] = (std::max)(widths[column], displayWidth(row.cells[column]));
	}
	return widths;
}

// Whether a cell holds anything but whitespace, without copying the cell.
bool cellHasText(const std::string &cell)
{
	for (std::size_t i = 0; i < cell.size(); ++i)
	{
		if (!isSpace(static_cast<unsigned char>(cell[i])))
			return true;
	}
	return false;
}

bool hasEmptyCellInColumn(const Table &table, std::size_t column)
{
	if (column >= table.columns)
		return false;
	for (std::size_t rowIndex = 0; rowIndex < table.rows.size(); ++rowIndex)
	{
		const Row &row = table.rows[rowIndex];
		if (!row.separator && column < row.cells.size() && !cellHasText(row.cells[column]))
			return true;
	}
	return false;
}

// A row whose first cell is empty would otherwise start with padding followed by the pipe that
// separates the first two columns. Re-parsing such a row strips that pipe as a leading pipe and
// silently drops the first column, so the pipe is forced back on.
bool rendersLeadingPipe(const Table &table)
{
	return table.leadingPipe || hasEmptyCellInColumn(table, 0);
}

// Mirrors rendersLeadingPipe for the trailing edge. A single column table without a leading pipe
// also needs one, because it has no separating pipe of its own and would be rendered as plain text
// that is no longer a table.
bool rendersTrailingPipe(const Table &table)
{
	if (table.trailingPipe || table.columns == 0)
		return table.trailingPipe;
	if (hasEmptyCellInColumn(table, table.columns - 1))
		return true;
	return table.columns < 2 && !rendersLeadingPipe(table);
}

std::size_t formattedTableOverhead(const Table &table)
{
	const bool leadingPipe = rendersLeadingPipe(table);
	const bool trailingPipe = rendersTrailingPipe(table);
	std::size_t overhead = leadingPipe ? 1 : 0;
	for (std::size_t column = 0; column < table.columns; ++column)
	{
		if (column > 0)
			overhead += 2;
		if (leadingPipe || column > 0)
			++overhead;
		if (trailingPipe && column + 1 == table.columns)
			overhead += 2;
	}
	return overhead;
}

std::size_t widthSum(const std::vector<std::size_t> &widths)
{
	std::size_t sum = 0;
	for (std::size_t i = 0; i < widths.size(); ++i)
		sum += widths[i];
	return sum;
}

bool containsSpace(const std::string &value)
{
	for (std::size_t i = 0; i < value.size(); ++i)
	{
		if (isSpace(static_cast<unsigned char>(value[i])))
			return true;
	}
	return false;
}

std::vector<bool> wrappableColumns(const Table &table, const std::vector<std::size_t> &headerWidths)
{
	std::vector<bool> result(table.columns, false);
	for (std::size_t rowIndex = 0; rowIndex < table.rows.size(); ++rowIndex)
	{
		const Row &row = table.rows[rowIndex];
		if (row.separator || rowIndex < table.separatorRow)
			continue;

		for (std::size_t column = 0; column < table.columns; ++column)
		{
			const std::size_t width = displayWidth(row.cells[column]);
			const std::size_t minimum = column < headerWidths.size() ? headerWidths[column] : static_cast<std::size_t>(3);
			if (width > minimum && containsSpace(row.cells[column]))
				result[column] = true;
		}
	}
	return result;
}

std::size_t reductionToSlackCap(
	const std::vector<std::size_t> &widths,
	const std::vector<std::size_t> &minimums,
	const std::vector<bool> &allowed,
	std::size_t slackCap)
{
	std::size_t reduction = 0;
	for (std::size_t column = 0; column < widths.size(); ++column)
	{
		if (!allowed[column])
			continue;
		const std::size_t slack = widths[column] > minimums[column] ? widths[column] - minimums[column] : 0;
		if (slack > slackCap)
			reduction += slack - slackCap;
	}
	return reduction;
}

void shrinkColumnsToBudget(std::vector<std::size_t> &widths, const std::vector<std::size_t> &minimums, const std::vector<bool> &allowed, std::size_t budget)
{
	const std::size_t currentWidth = widthSum(widths);
	if (currentWidth <= budget)
		return;

	const std::size_t requestedReduction = currentWidth - budget;
	std::size_t totalSlack = 0;
	std::size_t maxSlack = 0;
	for (std::size_t column = 0; column < widths.size(); ++column)
	{
		if (!allowed[column])
			continue;
		const std::size_t slack = widths[column] > minimums[column] ? widths[column] - minimums[column] : 0;
		maxSlack = (std::max)(maxSlack, slack);
		totalSlack += slack;
	}

	const std::size_t reduction = (std::min)(requestedReduction, totalSlack);
	if (reduction == 0)
		return;

	std::size_t low = 0;
	std::size_t high = maxSlack;
	while (low < high)
	{
		const std::size_t cap = low + (high - low) / 2;
		if (reductionToSlackCap(widths, minimums, allowed, cap) <= reduction)
			high = cap;
		else
			low = cap + 1;
	}

	const std::size_t slackCap = low;
	std::size_t remaining = reduction - reductionToSlackCap(widths, minimums, allowed, slackCap);
	for (std::size_t column = 0; column < widths.size(); ++column)
	{
		if (!allowed[column])
			continue;
		const std::size_t minimum = minimums[column];
		const std::size_t slack = widths[column] > minimum ? widths[column] - minimum : 0;
		std::size_t targetSlack = (std::min)(slack, slackCap);
		if (remaining > 0 && targetSlack == slackCap && targetSlack > 0)
		{
			--targetSlack;
			--remaining;
		}
		widths[column] = minimum + targetSlack;
	}
}

void growColumnsToBudget(
	std::vector<std::size_t> &widths,
	const std::vector<std::size_t> &naturalWidths,
	const std::vector<bool> &allowed,
	std::size_t budget)
{
	const std::size_t currentWidth = widthSum(widths);
	if (currentWidth >= budget)
		return;

	std::vector<std::size_t> deficits(widths.size(), 0);
	std::vector<std::size_t> zeroes(widths.size(), 0);
	std::size_t totalDeficit = 0;
	for (std::size_t column = 0; column < widths.size(); ++column)
	{
		if (!allowed[column] || widths[column] >= naturalWidths[column])
			continue;
		deficits[column] = naturalWidths[column] - widths[column];
		totalDeficit += deficits[column];
	}
	const std::size_t available = (std::min)(budget - currentWidth, totalDeficit);
	shrinkColumnsToBudget(deficits, zeroes, allowed, totalDeficit - available);
	for (std::size_t column = 0; column < widths.size(); ++column)
	{
		if (allowed[column])
			widths[column] = naturalWidths[column] - deficits[column];
	}
}

std::vector<std::size_t> targetColumnWidthsForTableWidth(const Table &table, std::size_t maxTableWidth)
{
	std::vector<std::size_t> naturalWidths = naturalColumnWidths(table);
	if (naturalWidths.empty())
		return naturalWidths;

	const std::size_t overhead = formattedTableOverhead(table);
	const std::size_t minimumBudget = naturalWidths.size();
	const std::size_t budget = maxTableWidth > overhead
		? (std::max)(maxTableWidth - overhead, minimumBudget)
		: minimumBudget;
	if (widthSum(naturalWidths) <= budget)
		return naturalWidths;

	const std::vector<std::size_t> headerWidths = headerColumnWidths(table);
	const std::vector<bool> canWrap = wrappableColumns(table, headerWidths);
	std::vector<std::size_t> widths(naturalWidths.size(), 3);
	std::vector<std::size_t> minimums(naturalWidths.size(), 3);

	for (std::size_t column = 0; column < naturalWidths.size(); ++column)
	{
		const std::size_t headerWidth = column < headerWidths.size() ? headerWidths[column] : static_cast<std::size_t>(3);
		if (canWrap[column])
		{
			minimums[column] = (std::min)(naturalWidths[column], (std::max)(headerWidth, minimumAutoWrapCellWidth));
			widths[column] = minimums[column];
		}
		else
		{
			minimums[column] = (std::min)(naturalWidths[column], (std::max)(headerWidth, static_cast<std::size_t>(3)));
			widths[column] = naturalWidths[column];
		}
	}

	if (widthSum(widths) > budget)
		shrinkColumnsToBudget(widths, minimums, canWrap, budget);

	if (widthSum(widths) > budget)
	{
		std::vector<bool> allColumns(widths.size(), true);
		std::vector<std::size_t> hardMinimums(widths.size(), minimumAutoWrapCellWidth);
		for (std::size_t column = 0; column < widths.size(); ++column)
			hardMinimums[column] = (std::min)(widths[column], minimumAutoWrapCellWidth);
		shrinkColumnsToBudget(widths, hardMinimums, allColumns, budget);
	}

	growColumnsToBudget(widths, naturalWidths, canWrap, budget);

	return widths;
}

std::size_t wrapCellsToColumnWidths(Table &table, std::size_t originalTargetRow, const std::vector<std::size_t> &columnWidths)
{
	if (table.separatorRow == static_cast<std::size_t>(-1) || columnWidths.size() < table.columns)
		return originalTargetRow;

	std::vector<Row> wrappedRows;
	wrappedRows.reserve(table.rows.size());
	std::size_t wrappedTargetRow = originalTargetRow;
	std::size_t nextId = nextRowId(table);

	for (std::size_t rowIndex = 0; rowIndex < table.rows.size(); ++rowIndex)
	{
		const Row &row = table.rows[rowIndex];
		if (row.separator || rowIndex <= table.separatorRow)
		{
			if (rowIndex == originalTargetRow)
				wrappedTargetRow = wrappedRows.size();
			wrappedRows.push_back(row);
			continue;
		}

		std::vector<std::vector<std::string>> cellSegments;
		cellSegments.reserve(table.columns);
		std::size_t segmentCount = 1;
		for (std::size_t column = 0; column < table.columns; ++column)
		{
			cellSegments.push_back(wrapCellSegments(row.cells[column], columnWidths[column]));
			segmentCount = (std::max)(segmentCount, cellSegments.back().size());
		}

		if (rowIndex == originalTargetRow)
			wrappedTargetRow = wrappedRows.size();

		for (std::size_t segmentIndex = 0; segmentIndex < segmentCount; ++segmentIndex)
		{
			Row wrapped;
			wrapped.id = segmentIndex == 0 ? row.id : nextId++;
			wrapped.cells.reserve(table.columns);
			for (std::size_t column = 0; column < table.columns; ++column)
			{
				const std::vector<std::string> &segments = cellSegments[column];
				wrapped.cells.push_back(segmentIndex < segments.size() ? segments[segmentIndex] : "");
			}
			wrappedRows.push_back(std::move(wrapped));
		}
	}

	table.rows = std::move(wrappedRows);
	return wrappedTargetRow;
}

std::size_t minimumManualColumnWidth(const Table &table, std::size_t column, const std::vector<std::size_t> &naturalWidths)
{
	const std::vector<std::size_t> headerWidths = headerColumnWidths(table);
	const std::size_t headerWidth = column < headerWidths.size() ? headerWidths[column] : static_cast<std::size_t>(3);
	const std::size_t naturalWidth = column < naturalWidths.size() ? naturalWidths[column] : headerWidth;
	return (std::min)(naturalWidth, (std::max)(headerWidth, static_cast<std::size_t>(3)));
}

std::size_t resizeColumnWidth(Table &table, std::size_t originalTargetRow, std::size_t column, bool widen, std::vector<std::size_t> &columnWidths)
{
	if (table.separatorRow == static_cast<std::size_t>(-1) || column >= table.columns)
		return originalTargetRow;

	columnWidths = currentColumnWidths(table);
	originalTargetRow = unwrapContinuationRows(table, originalTargetRow);
	if (column >= columnWidths.size())
		return originalTargetRow;

	const std::vector<std::size_t> naturalWidths = naturalColumnWidths(table);
	if (widen)
	{
		++columnWidths[column];
	}
	else
	{
		const std::size_t minimumWidth = minimumManualColumnWidth(table, column, naturalWidths);
		if (columnWidths[column] > minimumWidth)
			--columnWidths[column];
	}

	return wrapCellsToColumnWidths(table, originalTargetRow, columnWidths);
}

std::size_t nonEmptyCellCount(const Row &row)
{
	std::size_t count = 0;
	for (std::size_t column = 0; column < row.cells.size(); ++column)
	{
		if (cellHasText(row.cells[column]))
			++count;
	}
	return count;
}

// Column widths a wrap would have used, measured only over body rows that fill every column.
//
// Header rows are never wrapped, so a header wider than the wrap target would report a width the
// body was never split at. A continuation row must leave at least one column empty, so measuring
// the candidates too would let a hand-split row widen the very column it is tested against.
std::vector<std::size_t> wrappingReferenceWidths(const Table &table)
{
	std::vector<std::size_t> widths(table.columns, 1);
	for (std::size_t rowIndex = table.separatorRow + 1; rowIndex < table.rows.size(); ++rowIndex)
	{
		const Row &row = table.rows[rowIndex];
		if (row.separator || nonEmptyCellCount(row) != table.columns)
			continue;
		for (std::size_t column = 0; column < table.columns && column < row.cells.size(); ++column)
			widths[column] = (std::max)(widths[column], displayWidth(row.cells[column]));
	}
	return widths;
}

// Whether row could have been produced by wrapping the cells of previousSegment at widths.
//
// Wrapping leaves a checkable trace. It fills a cell's segments from the top, so a segment never
// sits under an empty one, and it never splits a cell that fits, so a cell that would still have
// fitted after the previous segment was never wrapped away from it. A row that breaks either rule
// is ordinary sparse data that merely looks like wrapping output, and merging it would destroy a
// record.
//
// The second test deliberately measures the whole cell rather than its first token. A segment can
// be a fragment of a construct that was hard-split mid-token, and re-tokenising such a fragment
// would under-measure it and reject a genuine continuation.
bool couldFollowWrappedSegment(
	const Row &previousSegment,
	const Row &row,
	std::size_t columns,
	const std::vector<std::size_t> &widths)
{
	if (previousSegment.cells.size() < columns)
		return false;

	for (std::size_t column = 0; column < columns; ++column)
	{
		const std::string &cell = row.cells[column];
		if (!cellHasText(cell))
			continue;

		const std::string &previousCell = previousSegment.cells[column];
		if (!cellHasText(previousCell))
			return false;

		const std::size_t width = column < widths.size() ? widths[column] : 0;
		if (displayWidth(previousCell) + 1 + displayWidth(trim(cell)) <= width)
			return false;
	}
	return true;
}

bool isLikelyContinuationRow(
	const Row &row,
	const Row &baseRow,
	const Row &previousSegment,
	std::size_t columns,
	const std::vector<std::size_t> &widths)
{
	if (columns < 2 || row.cells.size() < columns || baseRow.cells.size() < columns)
		return false;

	const std::size_t nonEmpty = nonEmptyCellCount(row);
	if (nonEmpty == 0 || nonEmpty == columns)
		return false;

	std::size_t emptyWhereBaseHasText = 0;
	for (std::size_t column = 0; column < columns; ++column)
	{
		if (!cellHasText(row.cells[column]) && cellHasText(baseRow.cells[column]))
			++emptyWhereBaseHasText;
	}

	const std::size_t requiredAnchors = (std::max)(static_cast<std::size_t>(1), columns / 3);
	if (emptyWhereBaseHasText < requiredAnchors)
		return false;

	return couldFollowWrappedSegment(previousSegment, row, columns, widths);
}

bool isAsciiAlphaNumeric(unsigned char ch)
{
	return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9');
}

bool isWordContinuationStart(const std::string &value)
{
	if (value.empty())
		return false;
	const unsigned char ch = static_cast<unsigned char>(value[0]);
	return isAsciiAlphaNumeric(ch) || ch == '_' || ch >= 0x80;
}

bool isWordContinuationEnd(const std::string &value)
{
	const std::string trimmed = trim(value);
	if (trimmed.empty())
		return false;
	const unsigned char ch = static_cast<unsigned char>(trimmed[trimmed.size() - 1]);
	return isAsciiAlphaNumeric(ch) || ch == '_' || ch == '-' || ch >= 0x80;
}

std::string firstToken(const std::string &value)
{
	std::size_t end = 0;
	while (end < value.size() && !isSpace(static_cast<unsigned char>(value[end])))
		end = nextUtf8Offset(value, end);
	return value.substr(0, end);
}

bool looksLikeSplitWordRemainder(const std::string &token)
{
	if (token.empty())
		return false;

	const std::size_t width = displayWidth(token);
	const unsigned char first = static_cast<unsigned char>(token[0]);
	if (first >= 0x80)
		return width <= 4;
	return width <= 2;
}

bool shouldJoinContinuationWithoutSpace(const std::string &target, const std::string &continuation)
{
	const std::string targetValue = trim(target);
	const std::string continuationValue = trim(continuation);
	if (targetValue.empty() || continuationValue.empty())
		return false;
	if (!isWordContinuationEnd(targetValue) || !isWordContinuationStart(continuationValue))
		return false;

	const unsigned char targetEnd = static_cast<unsigned char>(targetValue[targetValue.size() - 1]);
	const unsigned char continuationStart = static_cast<unsigned char>(continuationValue[0]);
	if (targetEnd == '-' && (isAsciiAlphaNumeric(continuationStart) || continuationStart >= 0x80))
		return true;

	return looksLikeSplitWordRemainder(firstToken(continuationValue));
}

void appendContinuationCell(std::string &target, const std::string &continuation)
{
	const std::string value = trim(continuation);
	if (value.empty())
		return;
	if (!trim(target).empty() && !shouldJoinContinuationWithoutSpace(target, value))
		target += " ";
	target += value;
}

std::vector<bool> continuationRowsToPreserve(const Table &table, std::size_t originalTargetRow)
{
	std::vector<bool> preserve(table.rows.size(), false);
	if (table.separatorRow == static_cast<std::size_t>(-1) || originalTargetRow >= table.rows.size())
		return preserve;

	std::vector<std::size_t> continuationBaseForRow(table.rows.size(), static_cast<std::size_t>(-1));
	const std::vector<std::size_t> widths = wrappingReferenceWidths(table);
	std::size_t baseRowIndex = static_cast<std::size_t>(-1);
	Row baseRow;
	Row previousSegment;
	for (std::size_t rowIndex = 0; rowIndex < table.rows.size(); ++rowIndex)
	{
		const Row &row = table.rows[rowIndex];
		if (row.separator || rowIndex <= table.separatorRow || baseRowIndex == static_cast<std::size_t>(-1) ||
			!isLikelyContinuationRow(row, baseRow, previousSegment, table.columns, widths))
		{
			if (!row.separator && rowIndex > table.separatorRow)
			{
				baseRowIndex = rowIndex;
				baseRow = row;
				previousSegment = row;
			}
			continue;
		}

		continuationBaseForRow[rowIndex] = baseRowIndex;
		for (std::size_t column = 0; column < table.columns; ++column)
			appendContinuationCell(baseRow.cells[column], row.cells[column]);
		previousSegment = row;
	}

	const std::size_t targetBaseRow = continuationBaseForRow[originalTargetRow];
	if (targetBaseRow == static_cast<std::size_t>(-1))
		return preserve;
	for (std::size_t rowIndex = 0; rowIndex < continuationBaseForRow.size(); ++rowIndex)
		preserve[rowIndex] = continuationBaseForRow[rowIndex] == targetBaseRow;
	return preserve;
}

std::size_t unwrapContinuationRows(Table &table, std::size_t originalTargetRow)
{
	if (table.separatorRow == static_cast<std::size_t>(-1))
		return originalTargetRow;

	const std::vector<bool> preserveContinuationRows = continuationRowsToPreserve(table, originalTargetRow);
	const std::vector<std::size_t> widths = wrappingReferenceWidths(table);
	std::vector<Row> unwrappedRows;
	unwrappedRows.reserve(table.rows.size());
	std::size_t targetRow = originalTargetRow;
	std::size_t baseRowIndex = static_cast<std::size_t>(-1);
	Row previousSegment;

	for (std::size_t rowIndex = 0; rowIndex < table.rows.size(); ++rowIndex)
	{
		const Row &row = table.rows[rowIndex];
		if (row.separator || rowIndex <= table.separatorRow || preserveContinuationRows[rowIndex] ||
			baseRowIndex == static_cast<std::size_t>(-1) ||
			!isLikelyContinuationRow(row, unwrappedRows[baseRowIndex], previousSegment, table.columns, widths))
		{
			if (rowIndex == originalTargetRow)
				targetRow = unwrappedRows.size();
			if (!row.separator && rowIndex > table.separatorRow)
			{
				baseRowIndex = unwrappedRows.size();
				previousSegment = row;
			}
			unwrappedRows.push_back(row);
			continue;
		}

		if (rowIndex == originalTargetRow)
			targetRow = baseRowIndex;

		Row &baseRow = unwrappedRows[baseRowIndex];
		for (std::size_t column = 0; column < table.columns; ++column)
			appendContinuationCell(baseRow.cells[column], row.cells[column]);
		previousSegment = row;
	}

	table.rows = std::move(unwrappedRows);
	return targetRow;
}

void appendSeparatorCell(std::string &line, Align align, std::size_t width, std::size_t minimumWidth)
{
	const std::size_t target = (std::max)(width, minimumWidth);
	if (target <= 1)
	{
		line.push_back('-');
		return;
	}
	if (target == 2)
	{
		if (align == Align::Left || align == Align::Center)
			line += ":-";
		else if (align == Align::Right)
			line += "-:";
		else
			line += "--";
		return;
	}

	if (align == Align::Center)
	{
		line.push_back(':');
		line.append(target - 2, '-');
		line.push_back(':');
	}
	else if (align == Align::Left)
	{
		line.push_back(':');
		line.append(target - 1, '-');
	}
	else if (align == Align::Right)
	{
		line.append(target - 1, '-');
		line.push_back(':');
	}
	else
	{
		line.append(target, '-');
	}
}

void appendPaddedCell(std::string &line, const std::string &cell, Align align, std::size_t width, std::size_t current, std::size_t *contentOffset)
{
	const std::size_t pad = width > current ? width - current : 0;
	std::size_t leftPad = 0;
	std::size_t rightPad = pad;

	if (align == Align::Right)
	{
		leftPad = pad;
		rightPad = 0;
	}
	else if (align == Align::Center)
	{
		leftPad = pad / 2;
		rightPad = pad - leftPad;
	}

	if (contentOffset)
		*contentOffset = leftPad;
	line.append(leftPad, ' ');
	line += cell;
	line.append(rightPad, ' ');
}

FormatResult formatTable(const Table &table, std::size_t targetRow, std::size_t targetColumn, const std::vector<std::size_t> *minimumWidths)
{
	const std::size_t separatorMinimumWidth = minimumWidths ? 1 : 3;
	std::vector<std::size_t> widths(table.columns, separatorMinimumWidth);
	std::vector<std::size_t> cellWidths(table.rows.size() * table.columns, 0);
	for (std::size_t rowIndex = 0; rowIndex < table.rows.size(); ++rowIndex)
	{
		const Row &row = table.rows[rowIndex];
		if (row.separator)
			continue;

		for (std::size_t column = 0; column < table.columns; ++column)
		{
			const std::size_t currentWidth = displayWidth(row.cells[column]);
			cellWidths[rowIndex * table.columns + column] = currentWidth;
			widths[column] = (std::max)(widths[column], currentWidth);
		}
	}
	if (minimumWidths)
	{
		for (std::size_t column = 0; column < table.columns && column < minimumWidths->size(); ++column)
			widths[column] = (std::max)(widths[column], (*minimumWidths)[column]);
	}

	FormatResult result;
	result.lines.reserve(table.rows.size());
	result.targetRow = targetRow < table.rows.size() ? targetRow : 0;
	result.targetColumn = targetColumn < table.columns ? targetColumn : 0;

	const bool leadingPipe = rendersLeadingPipe(table);
	const bool trailingPipe = rendersTrailingPipe(table);
	for (std::size_t rowIndex = 0; rowIndex < table.rows.size(); ++rowIndex)
	{
		const Row &row = table.rows[rowIndex];
		std::string line = leadingPipe ? "|" : "";
		std::size_t lineCapacity = leadingPipe ? 1 : 0;
		for (std::size_t column = 0; column < table.columns; ++column)
		{
			if (column > 0)
				lineCapacity += 2;
			if (leadingPipe || column > 0)
				++lineCapacity;
			if (row.separator)
			{
				lineCapacity += (std::max)(widths[column], separatorMinimumWidth);
			}
			else
			{
				const std::size_t currentWidth = cellWidths[rowIndex * table.columns + column];
				lineCapacity += row.cells[column].size() + (widths[column] > currentWidth ? widths[column] - currentWidth : 0);
			}
			if (trailingPipe && column + 1 == table.columns)
				lineCapacity += 2;
		}
		line.reserve(lineCapacity);

		for (std::size_t column = 0; column < table.columns; ++column)
		{
			if (column > 0)
				line += " |";
			if (leadingPipe || column > 0)
				line.push_back(' ');

			if (row.separator)
			{
				const std::size_t valueStart = line.size();
				appendSeparatorCell(line, table.alignments[column], widths[column], separatorMinimumWidth);
				if (rowIndex == result.targetRow && column == result.targetColumn)
					result.targetColumnOffset = valueStart;
			}
			else
			{
				std::size_t contentOffset = 0;
				const std::size_t cellStart = line.size();
				appendPaddedCell(line, row.cells[column], table.alignments[column], widths[column], cellWidths[rowIndex * table.columns + column], &contentOffset);
				if (rowIndex == result.targetRow && column == result.targetColumn)
					result.targetColumnOffset = cellStart + contentOffset;
			}

			if (trailingPipe && column + 1 == table.columns)
				line += " |";
		}

		result.lines.push_back(std::move(line));
	}

	return result;
}

FormatResult formatTable(const Table &table, std::size_t targetRow, std::size_t targetColumn)
{
	return formatTable(table, targetRow, targetColumn, NULL);
}

std::size_t nextEditableRow(const Table &table, std::size_t row)
{
	std::size_t next = row + 1;
	while (next < table.rows.size() && table.rows[next].separator)
		++next;
	return next;
}

std::size_t previousEditableRow(const Table &table, std::size_t row)
{
	if (row == 0)
		return 0;

	std::size_t previous = row - 1;
	while (previous > 0 && table.rows[previous].separator)
		--previous;
	return table.rows[previous].separator ? row : previous;
}

std::size_t editableRowCount(const Table &table)
{
	std::size_t count = 0;
	for (std::size_t i = 0; i < table.rows.size(); ++i)
	{
		if (!table.rows[i].separator)
			++count;
	}
	return count;
}

bool canDeleteRow(const Table &table, std::size_t row)
{
	if (row >= table.rows.size() || table.rows[row].separator || editableRowCount(table) <= 1)
		return false;
	return table.separatorRow == static_cast<std::size_t>(-1) || row + 1 != table.separatorRow;
}

std::size_t closestEditableRow(const Table &table, std::size_t row)
{
	if (table.rows.empty())
		return 0;

	if (row >= table.rows.size())
		row = table.rows.size() - 1;
	if (!table.rows[row].separator)
		return row;

	for (std::size_t next = row + 1; next < table.rows.size(); ++next)
	{
		if (!table.rows[next].separator)
			return next;
	}

	while (row > 0)
	{
		--row;
		if (!table.rows[row].separator)
			return row;
	}

	return 0;
}

std::size_t nextRowId(const Table &table)
{
	std::size_t id = 0;
	for (std::size_t i = 0; i < table.rows.size(); ++i)
		id = (std::max)(id, table.rows[i].id + 1);
	return id;
}

std::size_t rowById(const Table &table, std::size_t id, std::size_t fallback)
{
	for (std::size_t i = 0; i < table.rows.size(); ++i)
	{
		if (table.rows[i].id == id)
			return i;
	}
	return closestEditableRow(table, fallback);
}

bool isAsciiDigit(char ch)
{
	return ch >= '0' && ch <= '9';
}

// Both plugin cores accept the same strict grammar: [+-]? digits [. digits?] | [+-]? . digits,
// with an optional [eE][+-]digits exponent. Hex floats, "inf"/"nan" spellings, and Java-only
// suffixes like "1.5f" stay textual so both plugins sort them identically.
bool isStrictDecimalNumber(const std::string &value)
{
	const std::size_t length = value.size();
	std::size_t pos = 0;
	if (pos < length && (value[pos] == '+' || value[pos] == '-'))
		++pos;
	std::size_t mantissaDigits = 0;
	while (pos < length && isAsciiDigit(value[pos]))
	{
		++pos;
		++mantissaDigits;
	}
	if (pos < length && value[pos] == '.')
	{
		++pos;
		while (pos < length && isAsciiDigit(value[pos]))
		{
			++pos;
			++mantissaDigits;
		}
	}
	if (mantissaDigits == 0)
		return false;
	if (pos < length && (value[pos] == 'e' || value[pos] == 'E'))
	{
		++pos;
		if (pos < length && (value[pos] == '+' || value[pos] == '-'))
			++pos;
		std::size_t exponentDigits = 0;
		while (pos < length && isAsciiDigit(value[pos]))
		{
			++pos;
			++exponentDigits;
		}
		if (exponentDigits == 0)
			return false;
	}
	return pos == length;
}

int compareMagnitude(const std::string &left, const std::string &right)
{
	if (left.size() != right.size())
		return left.size() < right.size() ? -1 : 1;
	return left.compare(right);
}

// Add a signed mantissa offset without bounding the exponent or expanding powers of ten.
void shiftOrder(DecimalOrder &order, bool negative, std::size_t amount)
{
	if (amount == 0)
		return;
	std::string offset = std::to_string(amount);
	const bool subtract = order.negative != negative;
	if (compareMagnitude(order.digits, offset) < 0)
	{
		order.digits.swap(offset);
		order.negative = negative;
	}

	// The larger magnitude determines the sign and can absorb any borrow.
	int carry = 0;
	std::size_t j = offset.size();
	for (std::size_t i = order.digits.size(); i > 0 && (j > 0 || carry != 0); --i)
	{
		const int digit = j > 0 ? offset[--j] - '0' : 0;
		const int sum = order.digits[i - 1] - '0' + carry + (subtract ? -digit : digit);
		carry = sum < 0 ? -1 : (sum >= 10 ? 1 : 0);
		order.digits[i - 1] = static_cast<char>('0' + sum - 10 * carry);
	}
	if (carry > 0)
		order.digits.insert(0, 1, '1');
	const std::size_t first = order.digits.find_first_not_of('0');
	if (first == std::string::npos)
		order = DecimalOrder{};
	else
		order.digits.erase(0, first);
}

bool tryParseNumber(const std::string &value, DecimalNumber &number)
{
	if (!isStrictDecimalNumber(value))
		return false;

	const std::size_t start = value[0] == '+' || value[0] == '-' ? 1 : 0;
	const std::size_t exponent = value.find_first_of("eE", start);
	number.digits = value.substr(start, exponent - start);
	const std::size_t point = number.digits.find('.');
	const std::size_t integerDigits = point == std::string::npos ? number.digits.size() : point;
	if (point != std::string::npos)
		number.digits.erase(point, 1);
	const std::size_t first = number.digits.find_first_not_of('0');
	if (first == std::string::npos)
	{
		number = DecimalNumber{};
		return true;
	}
	number.sign = value[0] == '-' ? -1 : 1;
	number.digits.erase(number.digits.find_last_not_of('0') + 1);
	number.digits.erase(0, first);

	if (exponent != std::string::npos)
	{
		const std::size_t pos = exponent + 1;
		const std::size_t digit = value.find_first_not_of("+-0", pos);
		if (digit != std::string::npos)
		{
			number.order.negative = value[pos] == '-';
			number.order.digits = value.substr(digit);
		}
	}
	const bool negative = integerDigits < first;
	shiftOrder(number.order, negative, negative ? first - integerDigits : integerDigits - first);
	return true;
}

int compareNumbers(const DecimalNumber &left, const DecimalNumber &right)
{
	if (left.sign != right.sign)
		return left.sign < right.sign ? -1 : 1;
	if (left.sign == 0)
		return 0;
	const DecimalNumber &a = left.sign > 0 ? left : right;
	const DecimalNumber &b = left.sign > 0 ? right : left;
	if (a.order.negative != b.order.negative)
		return a.order.negative ? -1 : 1;
	const int order = a.order.negative ? compareMagnitude(b.order.digits, a.order.digits)
	                                  : compareMagnitude(a.order.digits, b.order.digits);
	// A longer significand with the same prefix has a nonzero suffix after trimming.
	return order != 0 ? order : a.digits.compare(b.digits);
}

bool isUtf8Continuation(unsigned char ch)
{
	return (ch & 0xC0) == 0x80;
}

unsigned int readUtf8CodePoint(const std::string &value, std::size_t &offset)
{
	const unsigned char ch = static_cast<unsigned char>(value[offset]);
	if ((ch & 0x80) == 0)
	{
		++offset;
		return ch;
	}

	if ((ch & 0xE0) == 0xC0 && offset + 1 < value.size() && isUtf8Continuation(static_cast<unsigned char>(value[offset + 1])))
	{
		const unsigned int cp = static_cast<unsigned int>(((ch & 0x1F) << 6) |
			(static_cast<unsigned char>(value[offset + 1]) & 0x3F));
		offset += 2;
		return cp;
	}

	if ((ch & 0xF0) == 0xE0 && offset + 2 < value.size() &&
		isUtf8Continuation(static_cast<unsigned char>(value[offset + 1])) &&
		isUtf8Continuation(static_cast<unsigned char>(value[offset + 2])))
	{
		const unsigned int cp = static_cast<unsigned int>(((ch & 0x0F) << 12) |
			((static_cast<unsigned char>(value[offset + 1]) & 0x3F) << 6) |
			(static_cast<unsigned char>(value[offset + 2]) & 0x3F));
		offset += 3;
		return cp;
	}

	if ((ch & 0xF8) == 0xF0 && offset + 3 < value.size() &&
		isUtf8Continuation(static_cast<unsigned char>(value[offset + 1])) &&
		isUtf8Continuation(static_cast<unsigned char>(value[offset + 2])) &&
		isUtf8Continuation(static_cast<unsigned char>(value[offset + 3])))
	{
		const unsigned int cp = static_cast<unsigned int>(((ch & 0x07) << 18) |
			((static_cast<unsigned char>(value[offset + 1]) & 0x3F) << 12) |
			((static_cast<unsigned char>(value[offset + 2]) & 0x3F) << 6) |
			(static_cast<unsigned char>(value[offset + 3]) & 0x3F));
		offset += 4;
		return cp;
	}

	++offset;
	return ch;
}

void appendUtf8(std::string &result, unsigned int cp)
{
	if (cp <= 0x7F)
	{
		result.push_back(static_cast<char>(cp));
	}
	else if (cp <= 0x7FF)
	{
		result.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
		result.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
	}
	else if (cp <= 0xFFFF)
	{
		result.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
		result.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
		result.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
	}
	else
	{
		result.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
		result.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
		result.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
		result.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
	}
}

unsigned int foldCaseCodePoint(unsigned int cp)
{
	if (cp >= 'A' && cp <= 'Z')
		return cp + ('a' - 'A');
	if (cp >= 0x00C0 && cp <= 0x00D6)
		return cp + 0x20;
	if (cp >= 0x00D8 && cp <= 0x00DE)
		return cp + 0x20;
	if (cp == 0x0178)
		return 0x00FF;
	if (cp >= 0x0391 && cp <= 0x03A1)
		return cp + 0x20;
	if (cp >= 0x03A3 && cp <= 0x03AB)
		return cp + 0x20;
	if (cp >= 0x0400 && cp <= 0x040F)
		return cp + 0x50;
	if (cp >= 0x0410 && cp <= 0x042F)
		return cp + 0x20;

	switch (cp)
	{
		case 0x0386:
			return 0x03AC;
		case 0x0388:
			return 0x03AD;
		case 0x0389:
			return 0x03AE;
		case 0x038A:
			return 0x03AF;
		case 0x038C:
			return 0x03CC;
		case 0x038E:
			return 0x03CD;
		case 0x038F:
			return 0x03CE;
		default:
			return cp;
	}
}

std::string foldCaseForSort(const std::string &value)
{
	std::string folded;
	folded.reserve(value.size());
	for (std::size_t offset = 0; offset < value.size();)
	{
		const unsigned int cp = readUtf8CodePoint(value, offset);
		if (isCombiningCodePoint(cp) || isVariationSelector(cp) || isEmojiModifier(cp) || isEmojiTag(cp) || isFormatCodePoint(cp))
			continue;

		switch (cp)
		{
			case 0x00C0: case 0x00C1: case 0x00C2: case 0x00C3: case 0x00C4: case 0x00C5:
			case 0x00E0: case 0x00E1: case 0x00E2: case 0x00E3: case 0x00E4: case 0x00E5:
				appendUtf8(folded, 'a');
				break;
			case 0x00C6: case 0x00E6:
				appendUtf8(folded, 'a');
				appendUtf8(folded, 'e');
				break;
			case 0x00C7: case 0x00E7:
				appendUtf8(folded, 'c');
				break;
			case 0x00D0: case 0x00F0:
				appendUtf8(folded, 'd');
				break;
			case 0x00C8: case 0x00C9: case 0x00CA: case 0x00CB:
			case 0x00E8: case 0x00E9: case 0x00EA: case 0x00EB:
				appendUtf8(folded, 'e');
				break;
			case 0x00CC: case 0x00CD: case 0x00CE: case 0x00CF:
			case 0x00EC: case 0x00ED: case 0x00EE: case 0x00EF:
				appendUtf8(folded, 'i');
				break;
			case 0x00D1: case 0x00F1:
				appendUtf8(folded, 'n');
				break;
			case 0x00D2: case 0x00D3: case 0x00D4: case 0x00D5: case 0x00D6: case 0x00D8:
			case 0x00F2: case 0x00F3: case 0x00F4: case 0x00F5: case 0x00F6: case 0x00F8:
				appendUtf8(folded, 'o');
				break;
			case 0x00D9: case 0x00DA: case 0x00DB: case 0x00DC:
			case 0x00F9: case 0x00FA: case 0x00FB: case 0x00FC:
				appendUtf8(folded, 'u');
				break;
			case 0x00DD: case 0x00FD: case 0x00FF:
				appendUtf8(folded, 'y');
				break;
			case 0x00DE: case 0x00FE:
				appendUtf8(folded, 't');
				appendUtf8(folded, 'h');
				break;
			case 0x00DF:
				appendUtf8(folded, 's');
				appendUtf8(folded, 's');
				break;
			default:
				appendUtf8(folded, foldCaseCodePoint(cp));
				break;
		}
	}
	return folded;
}

int compareCodePointOrder(const std::string &left, const std::string &right)
{
	std::size_t leftOffset = 0;
	std::size_t rightOffset = 0;
	while (leftOffset < left.size() && rightOffset < right.size())
	{
		const unsigned int leftCp = readUtf8CodePoint(left, leftOffset);
		const unsigned int rightCp = readUtf8CodePoint(right, rightOffset);
		if (leftCp < rightCp)
			return -1;
		if (leftCp > rightCp)
			return 1;
	}
	if (leftOffset < left.size())
		return 1;
	if (rightOffset < right.size())
		return -1;
	return 0;
}

SortKey makeSortKey(const std::string &value)
{
	SortKey key;
	key.text = trim(value);
	key.foldedText = foldCaseForSort(key.text);
	key.numeric = tryParseNumber(key.text, key.number);
	return key;
}

int compareSortKeys(const SortKey &left, const SortKey &right)
{
	if (left.numeric != right.numeric)
		return left.numeric ? -1 : 1;
	if (left.numeric)
	{
		const int number = compareNumbers(left.number, right.number);
		if (number != 0)
			return number;
	}

	const int text = compareCodePointOrder(left.foldedText, right.foldedText);
	if (text != 0)
		return text;
	return compareCodePointOrder(left.text, right.text);
}

std::size_t sortRows(Table &table, std::size_t column, bool ascending, std::size_t currentRowId, std::size_t fallbackRow)
{
	if (column >= table.columns || table.rows.empty())
		return closestEditableRow(table, fallbackRow);

	const std::size_t firstDataRow = table.separatorRow != static_cast<std::size_t>(-1) ? table.separatorRow + 1 : 0;
	if (firstDataRow >= table.rows.size())
		return rowById(table, currentRowId, fallbackRow);

	std::vector<SortEntry> entries;
	entries.reserve(table.rows.size() - firstDataRow);
	for (std::size_t i = firstDataRow; i < table.rows.size(); ++i)
	{
		SortEntry entry;
		entry.key = makeSortKey(table.rows[i].cells[column]);
		entry.row = std::move(table.rows[i]);
		entries.push_back(std::move(entry));
	}

	std::stable_sort(entries.begin(), entries.end(),
		[ascending](const SortEntry &left, const SortEntry &right)
		{
			const int compared = compareSortKeys(left.key, right.key);
			if (compared == 0)
				return false;
			return ascending ? compared < 0 : compared > 0;
		});

	for (std::size_t i = 0; i < entries.size(); ++i)
		table.rows[firstDataRow + i] = std::move(entries[i].row);

	return rowById(table, currentRowId, fallbackRow);
}

void insertEmptyRow(Table &table, std::size_t index)
{
	Row row;
	row.id = nextRowId(table);
	row.cells.assign(table.columns, std::string());
	if (index > table.rows.size())
		index = table.rows.size();
	table.rows.insert(table.rows.begin() + static_cast<std::ptrdiff_t>(index), std::move(row));
	if (table.separatorRow != static_cast<std::size_t>(-1) && index <= table.separatorRow)
		++table.separatorRow;
}

void removeColumn(Table &table, std::size_t column)
{
	if (table.columns <= 1 || column >= table.columns)
		return;

	for (std::size_t i = 0; i < table.rows.size(); ++i)
		table.rows[i].cells.erase(table.rows[i].cells.begin() + static_cast<std::ptrdiff_t>(column));
	table.alignments.erase(table.alignments.begin() + static_cast<std::ptrdiff_t>(column));
	--table.columns;
}

void insertColumn(Table &table, std::size_t column)
{
	if (column > table.columns)
		column = table.columns;

	for (std::size_t i = 0; i < table.rows.size(); ++i)
		table.rows[i].cells.insert(table.rows[i].cells.begin() + static_cast<std::ptrdiff_t>(column), std::string());
	table.alignments.insert(table.alignments.begin() + static_cast<std::ptrdiff_t>(column), Align::None);
	++table.columns;
}

void moveColumn(Table &table, std::size_t from, std::size_t to)
{
	if (from >= table.columns || to >= table.columns || from == to)
		return;

	for (std::size_t i = 0; i < table.rows.size(); ++i)
	{
		std::string value = std::move(table.rows[i].cells[from]);
		table.rows[i].cells.erase(table.rows[i].cells.begin() + static_cast<std::ptrdiff_t>(from));
		table.rows[i].cells.insert(table.rows[i].cells.begin() + static_cast<std::ptrdiff_t>(to), std::move(value));
	}

	const Align align = table.alignments[from];
	table.alignments.erase(table.alignments.begin() + static_cast<std::ptrdiff_t>(from));
	table.alignments.insert(table.alignments.begin() + static_cast<std::ptrdiff_t>(to), align);
}

void setResultFromFormat(EditResult &result, FormatResult &formatted)
{
	result.lines = std::move(formatted.lines);
	result.targetRow = formatted.targetRow;
	result.targetColumn = formatted.targetColumn;
	result.targetColumnOffset = formatted.targetColumnOffset;
}

// Whether the formatted table differs from the document rows it was built from, so that a
// successful no-op such as aligning an already aligned table reports changed == false.
bool differsFromSourceRows(const std::vector<std::string> &produced,
	const std::vector<std::string> &lines,
	std::size_t firstRow,
	std::size_t lastRow)
{
	if (produced.size() != lastRow - firstRow + 1)
		return true;
	for (std::size_t i = 0; i < produced.size(); ++i)
	{
		if (produced[i] != lines[firstRow + i])
			return true;
	}
	return false;
}

std::vector<std::vector<std::string> > parseDelimitedRows(const std::string &text, char delimiter,
	std::vector<std::size_t> *recordStarts = nullptr);

char detectDelimiter(const std::string &text)
{
	std::size_t tabs = 0;
	std::size_t commas = 0;
	bool firstDelimitedRecord = true;
	bool inQuotes = false;
	bool cellBlank = true;

	for (std::size_t i = 0; i < text.size(); ++i)
	{
		const char ch = text[i];
		if (inQuotes)
		{
			if (ch == '"' && i + 1 < text.size() && text[i + 1] == '"')
				++i;
			else if (ch == '"')
			{
				inQuotes = false;
				// A comma after the first quoted field rules out TSV, even with trailing tab padding.
				std::size_t next = i + 1;
				while (next < text.size() && text[next] == ' ')
					++next;
				if (tabs == 0 && commas == 0 && next < text.size() && text[next] == ',')
					return ',';
			}
		}
		else if (ch == '"' && cellBlank)
		{
			inQuotes = true;
		}
		else if (ch == '\t' && firstDelimitedRecord)
		{
			++tabs;
			cellBlank = true;
		}
		else if (ch == ',')
		{
			++commas;
			cellBlank = true;
		}
		else if (ch == '\r' || ch == '\n')
		{
			if (firstDelimitedRecord && tabs > 0)
				return '\t';
			if (commas > 0)
				firstDelimitedRecord = false;
			cellBlank = true;
		}
		else if (!isSpace(static_cast<unsigned char>(ch)))
		{
			cellBlank = false;
		}
	}

	if (tabs > 0)
		return '\t';
	if (text.find('\t') == std::string::npos)
		return ',';

	// Compare logical body records using each delimiter's quote grammar.
	// A populated tab-separated field is stronger evidence than tab padding;
	// punctuation commas in occasional TSV cells need not imply CSV.
	std::vector<std::size_t> csvStarts;
	std::vector<std::size_t> tsvStarts;
	const auto csv = parseDelimitedRows(text, ',', &csvStarts);
	const auto tsv = parseDelimitedRows(text, '\t', &tsvStarts);
	std::size_t csvRecords = 0;
	std::size_t leadingTabs = 0;
	std::size_t tsvRecords = 0;
	for (std::size_t row = 1; row < csv.size(); ++row)
	{
		if (csv[row].size() > 1)
		{
			++csvRecords;
			if (csv[row][0].find('\t') != std::string::npos)
				++leadingTabs;
		}
	}
	std::size_t csvStartIndex = 0;
	for (std::size_t row = 1; row < tsv.size(); ++row)
	{
		// Physical continuations inside CSV fields are not new TSV records.
		// The opening record still supplies evidence for an empty first field.
		while (csvStartIndex < csvStarts.size() && csvStarts[csvStartIndex] < tsvStarts[row])
			++csvStartIndex;
		if (!csv.empty() && (csvStartIndex == csvStarts.size() || csvStarts[csvStartIndex] != tsvStarts[row]))
			continue;
		for (std::size_t column = 1; column < tsv[row].size(); ++column)
		{
			if (!trim(tsv[row][column]).empty())
			{
				++tsvRecords;
				break;
			}
		}
	}
	return tsvRecords > csvRecords || (tsvRecords > 0 && tsvRecords == csvRecords && leadingTabs == csvRecords) ? '\t' : ',';
}

bool hasDelimitedStructure(const std::string &text, char delimiter)
{
	const std::string &value = text;
	if (value.empty())
		return false;
	bool inQuotes = false;
	bool cellBlank = true;
	bool foundDelimiter = false;
	for (std::size_t i = 0; i < value.size(); ++i)
	{
		const char ch = value[i];
		if (inQuotes)
		{
			if (ch == '"' && i + 1 < value.size() && value[i + 1] == '"')
				++i;
			else if (ch == '"')
				inQuotes = false;
		}
		else if (ch == '"' && cellBlank)
		{
			inQuotes = true;
		}
		else if (ch == delimiter)
		{
			foundDelimiter = true;
			cellBlank = true;
		}
		else if (ch == '\r' || ch == '\n')
		{
			cellBlank = true;
		}
		else if (!isSpace(static_cast<unsigned char>(ch)))
		{
			cellBlank = false;
		}
	}
	return foundDelimiter && !inQuotes;
}

bool hasCellContent(const std::vector<std::string> &row)
{
	for (std::size_t i = 0; i < row.size(); ++i)
	{
		if (!trim(row[i]).empty())
			return true;
	}
	return false;
}

void addDelimitedRow(std::vector<std::vector<std::string> > &rows,
	const std::vector<std::string> &row, bool hasDelimitedSyntax,
	std::vector<std::size_t> *recordStarts, std::size_t recordStart)
{
	if (hasCellContent(row) || hasDelimitedSyntax)
	{
		rows.push_back(row);
		if (recordStarts)
			recordStarts->push_back(recordStart);
	}
}

std::vector<std::vector<std::string> > parseDelimitedRows(const std::string &text, char delimiter,
	std::vector<std::size_t> *recordStarts)
{
	std::vector<std::vector<std::string> > rows;
	std::vector<std::string> row;
	std::string cell;
	bool inQuotes = false;
	bool closedQuotedField = false;
	bool recordHasDelimitedSyntax = false;
	std::size_t recordStart = 0;

	for (std::size_t i = 0; i < text.size(); ++i)
	{
		const char ch = text[i];
		if (inQuotes)
		{
			if (ch == '"')
			{
				if (i + 1 < text.size() && text[i + 1] == '"')
				{
					cell += '"';
					++i;
				}
				else
				{
					inQuotes = false;
					closedQuotedField = true;
				}
			}
			else if (ch == '\r' || ch == '\n')
			{
				cell += ' ';
				if (ch == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
					++i;
			}
			else
			{
				cell += ch;
			}
			continue;
		}

		if (closedQuotedField)
		{
			if (ch == delimiter)
			{
				row.push_back(trim(cell));
				cell.clear();
				closedQuotedField = false;
				recordHasDelimitedSyntax = true;
			}
			else if (ch == '\r' || ch == '\n')
			{
				row.push_back(trim(cell));
				cell.clear();
				addDelimitedRow(rows, row, recordHasDelimitedSyntax, recordStarts, recordStart);
				row.clear();
				closedQuotedField = false;
				recordHasDelimitedSyntax = false;
				if (ch == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
					++i;
				recordStart = i + 1;
			}
			else if (isSpace(static_cast<unsigned char>(ch)))
			{
				cell += ch;
			}
			else
			{
				return std::vector<std::vector<std::string> >();
			}
			continue;
		}

		if (ch == '"' && trim(cell).empty())
		{
			cell.clear();
			inQuotes = true;
			recordHasDelimitedSyntax = true;
			continue;
		}

		if (ch == delimiter)
		{
			row.push_back(trim(cell));
			cell.clear();
			recordHasDelimitedSyntax = true;
			continue;
		}

		if (ch == '\r' || ch == '\n')
		{
			row.push_back(trim(cell));
			cell.clear();
			addDelimitedRow(rows, row, recordHasDelimitedSyntax, recordStarts, recordStart);
			row.clear();
			recordHasDelimitedSyntax = false;
			if (ch == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
				++i;
			recordStart = i + 1;
			continue;
		}

		cell += ch;
	}

	if (inQuotes)
		return std::vector<std::vector<std::string> >();

	row.push_back(trim(cell));
	addDelimitedRow(rows, row, recordHasDelimitedSyntax, recordStarts, recordStart);
	return rows;
}

std::string escapeMarkdownCell(const std::string &cell)
{
	std::string escaped;
	for (std::size_t i = 0; i < cell.size(); ++i)
	{
		const char ch = cell[i];
		if (ch == '|' && !isEscaped(cell, i))
			escaped += "\\|";
		else if (ch == '\r' || ch == '\n')
			escaped += ' ';
		else
			escaped += ch;
	}
	return escaped;
}

Table tableFromRows(const std::vector<std::vector<std::string> > &rows)
{
	Table table;
	table.columns = 1;
	for (std::size_t rowIndex = 0; rowIndex < rows.size(); ++rowIndex)
		table.columns = (std::max)(table.columns, rows[rowIndex].size());

	for (std::size_t rowIndex = 0; rowIndex < rows.size(); ++rowIndex)
	{
		Row row;
		row.id = table.rows.size();
		row.cells.reserve(table.columns);
		for (std::size_t column = 0; column < table.columns; ++column)
			row.cells.push_back(column < rows[rowIndex].size() ? escapeMarkdownCell(rows[rowIndex][column]) : std::string());
		table.rows.push_back(row);

		if (rowIndex == 0)
		{
			Row separator;
			separator.separator = true;
			separator.id = table.rows.size();
			separator.cells.assign(table.columns, "---");
			table.separatorRow = table.rows.size();
			table.rows.push_back(separator);
		}
	}

	table.alignments.assign(table.columns, Align::None);
	return table;
}

Table emptyTable(std::size_t columns, std::size_t dataRows)
{
	Table table;
	table.columns = (std::max)(columns, static_cast<std::size_t>(1));
	table.separatorRow = 1;
	table.alignments.assign(table.columns, Align::None);

	Row header;
	header.id = table.rows.size();
	for (std::size_t column = 0; column < table.columns; ++column)
		header.cells.push_back(std::string("Column ") + std::to_string(column + 1));
	table.rows.push_back(header);

	Row separator;
	separator.separator = true;
	separator.id = table.rows.size();
	separator.cells.assign(table.columns, "---");
	table.rows.push_back(separator);

	for (std::size_t rowIndex = 0; rowIndex < dataRows; ++rowIndex)
	{
		Row row;
		row.id = table.rows.size();
		row.cells.assign(table.columns, std::string());
		table.rows.push_back(row);
	}

	return table;
}
}

bool isPotentialTableLine(const std::string &line)
{
	for (std::size_t i = 0; i < line.size(); ++i)
	{
		if (line[i] == '|' && !isEscaped(line, i))
			return true;
	}
	return false;
}

std::size_t columnFromCursor(const std::string &line, std::size_t byteColumn)
{
	std::size_t column = 0;
	bool skippedLeadingPipe = false;
	const bool hasLeadingPipe = startsWithUnescapedPipe(line);
	const std::size_t limit = (std::min)(byteColumn, line.size());

	for (std::size_t i = 0; i < limit; ++i)
	{
		if (line[i] == '|' && !isEscaped(line, i))
		{
			if (hasLeadingPipe && !skippedLeadingPipe)
				skippedLeadingPipe = true;
			else
				++column;
		}
	}
	return column;
}

bool isPotentialSeparatorLine(const std::string &line)
{
	if (!isPotentialTableLine(line))
		return false;

	Row separator;
	separator.cells = splitCells(line);
	return isSeparatorRow(separator) || isShortSeparatorLine(line);
}

namespace
{
bool isSeparatorForHeader(const std::string &headerLine, const std::string &separatorLine)
{
	if (!isPotentialSeparatorLine(separatorLine))
		return false;
	return splitCells(headerLine).size() == splitCells(separatorLine).size();
}

// Returns the table whose header sits directly above separatorRow, or a not-found range when those
// two lines do not form a header/separator pair.
TableRange tableRangeWithSeparatorAt(const std::vector<std::string> &lines, std::size_t separatorRow)
{
	TableRange range;
	const std::size_t firstRow = separatorRow - 1;
	if (!isPotentialTableLine(lines[firstRow]))
		return range;
	if (!isSeparatorForHeader(lines[firstRow], lines[separatorRow]))
		return range;

	range.found = true;
	range.firstRow = firstRow;
	range.lastRow = tableRangeEnd(lines, firstRow, separatorRow);
	return range;
}

// Returns the loop value that resumes scanning after range. The caller's for increment turns it
// into lastRow + 2, so the next header candidate is the first row past the table and discovered
// ranges can never overlap - not even when the table ended on a row that still carries pipes.
std::size_t nextSeparatorCandidate(const TableRange &range)
{
	return range.lastRow + 1;
}
}

TableRange findTableRange(const std::vector<std::string> &lines, int row)
{
	TableRange result;
	if (lines.empty() || row < 0)
		return result;

	const std::size_t targetRow = static_cast<std::size_t>(row);
	if (targetRow >= lines.size())
		return result;

	for (std::size_t separatorRow = 1; separatorRow < lines.size(); ++separatorRow)
	{
		const TableRange range = tableRangeWithSeparatorAt(lines, separatorRow);
		if (!range.found)
			continue;
		if (targetRow < range.firstRow)
		{
			// Tables are discovered in document order, so no later one can contain the row.
			return result;
		}
		if (targetRow <= range.lastRow)
			return range;

		separatorRow = nextSeparatorCandidate(range);
	}

	return result;
}

std::vector<TableRange> findTableRanges(const std::vector<std::string> &lines)
{
	std::vector<TableRange> ranges;
	for (std::size_t separatorRow = 1; separatorRow < lines.size(); ++separatorRow)
	{
		const TableRange range = tableRangeWithSeparatorAt(lines, separatorRow);
		if (!range.found)
			continue;
		ranges.push_back(range);
		separatorRow = nextSeparatorCandidate(range);
	}
	return ranges;
}

EditResult apply(const std::vector<std::string> &lines, int row, int column, Action action)
{
	EditResult result;
	if (lines.empty())
	{
		result.message = "No table found";
		return result;
	}

	std::size_t sourceRow = row < 0 ? 0 : static_cast<std::size_t>(row);
	if (sourceRow >= lines.size())
		sourceRow = lines.size() - 1;

	const TableRange tableRange = findTableRange(lines, static_cast<int>(sourceRow));
	if (!tableRange.found)
	{
		result.message = "No Markdown table found";
		return result;
	}

	std::size_t tableRow = sourceRow - tableRange.firstRow;

	Table table = parseTable(lines, tableRange.firstRow, tableRange.lastRow);
	if (!isMarkdownTable(table))
	{
		result.message = "No Markdown table found";
		return result;
	}

	if (tableRow >= table.rows.size())
		tableRow = table.rows.size() - 1;
	std::size_t tableColumn = column < 0 ? 0 : static_cast<std::size_t>(column);
	if (tableColumn >= table.columns)
		tableColumn = table.columns - 1;

	std::size_t targetRow = tableRow;
	std::size_t targetColumn = tableColumn;
	const std::size_t currentRowId = table.rows[tableRow].id;
	std::vector<std::size_t> minimumWidths;

	switch (action)
	{
		case Action::NextCell:
			if (targetColumn + 1 < table.columns)
			{
				++targetColumn;
			}
			else
			{
				targetColumn = 0;
				targetRow = nextEditableRow(table, targetRow);
				if (targetRow >= table.rows.size())
					insertEmptyRow(table, table.rows.size());
			}
			break;

		case Action::PreviousCell:
			if (targetColumn > 0)
			{
				--targetColumn;
			}
			else
			{
				targetColumn = table.columns - 1;
				targetRow = previousEditableRow(table, targetRow);
			}
			break;

		case Action::InsertRowBelow:
			targetRow = nextEditableRow(table, tableRow);
			insertEmptyRow(table, targetRow);
			break;

		case Action::DeleteRow:
			if (canDeleteRow(table, tableRow))
			{
				table.rows.erase(table.rows.begin() + static_cast<std::ptrdiff_t>(tableRow));
				if (table.separatorRow != static_cast<std::size_t>(-1) && tableRow < table.separatorRow)
					--table.separatorRow;
				targetRow = closestEditableRow(table, tableRow);
			}
			break;

		case Action::InsertColumnRight:
			insertColumn(table, tableColumn + 1);
			targetColumn = tableColumn + 1;
			break;

		case Action::DeleteColumn:
			removeColumn(table, tableColumn);
			targetColumn = tableColumn >= table.columns ? table.columns - 1 : tableColumn;
			break;

		case Action::NarrowColumn:
			targetRow = resizeColumnWidth(table, tableRow, tableColumn, false, minimumWidths);
			break;

		case Action::WidenColumn:
			targetRow = resizeColumnWidth(table, tableRow, tableColumn, true, minimumWidths);
			break;

		case Action::MoveRowUp:
			if (tableRow > 0 && !table.rows[tableRow].separator && !table.rows[tableRow - 1].separator)
			{
				std::swap(table.rows[tableRow], table.rows[tableRow - 1]);
				targetRow = tableRow - 1;
			}
			break;

		case Action::MoveRowDown:
			if (tableRow + 1 < table.rows.size() && !table.rows[tableRow].separator && !table.rows[tableRow + 1].separator)
			{
				std::swap(table.rows[tableRow], table.rows[tableRow + 1]);
				targetRow = tableRow + 1;
			}
			break;

		case Action::MoveColumnLeft:
			if (tableColumn > 0)
			{
				moveColumn(table, tableColumn, tableColumn - 1);
				targetColumn = tableColumn - 1;
			}
			break;

		case Action::MoveColumnRight:
			if (tableColumn + 1 < table.columns)
			{
				moveColumn(table, tableColumn, tableColumn + 1);
				targetColumn = tableColumn + 1;
			}
			break;

		case Action::SortRowsAscending:
			targetRow = sortRows(table, tableColumn, true, currentRowId, tableRow);
			break;

		case Action::SortRowsDescending:
			targetRow = sortRows(table, tableColumn, false, currentRowId, tableRow);
			break;

		case Action::WrapLongCells:
			targetRow = wrapLongCells(table, tableRow);
			break;

		case Action::Align:
			break;
	}

	FormatResult formatted = minimumWidths.empty()
		? formatTable(table, targetRow, targetColumn)
		: formatTable(table, targetRow, targetColumn, &minimumWidths);
	setResultFromFormat(result, formatted);
	result.ok = true;
	result.changed = differsFromSourceRows(result.lines, lines, tableRange.firstRow, tableRange.lastRow);
	return result;
}

EditResult applyWrappedToWidth(const std::vector<std::string> &lines, int row, int column, std::size_t maxTableWidth)
{
	EditResult result;
	if (lines.empty())
	{
		result.message = "No table found";
		return result;
	}

	std::size_t sourceRow = row < 0 ? 0 : static_cast<std::size_t>(row);
	if (sourceRow >= lines.size())
		sourceRow = lines.size() - 1;

	const TableRange tableRange = findTableRange(lines, static_cast<int>(sourceRow));
	if (!tableRange.found)
	{
		result.message = "No Markdown table found";
		return result;
	}

	std::size_t tableRow = sourceRow - tableRange.firstRow;
	Table table = parseTable(lines, tableRange.firstRow, tableRange.lastRow);
	if (!isMarkdownTable(table))
	{
		result.message = "No Markdown table found";
		return result;
	}

	if (tableRow >= table.rows.size())
		tableRow = table.rows.size() - 1;
	std::size_t tableColumn = column < 0 ? 0 : static_cast<std::size_t>(column);
	if (tableColumn >= table.columns)
		tableColumn = table.columns - 1;

	tableRow = unwrapContinuationRows(table, tableRow);
	const std::vector<std::size_t> columnWidths = targetColumnWidthsForTableWidth(table, maxTableWidth);
	const std::size_t targetRow = wrapCellsToColumnWidths(table, tableRow, columnWidths);
	FormatResult formatted = formatTable(table, targetRow, tableColumn, &columnWidths);
	setResultFromFormat(result, formatted);
	result.ok = true;
	result.changed = differsFromSourceRows(result.lines, lines, tableRange.firstRow, tableRange.lastRow);
	return result;
}

EditResult convertDelimitedToTable(const std::string &text)
{
	EditResult result;
	// Tabs at the edges delimit empty TSV cells and must reach the parser.
	const std::string value = text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? text.substr(3) : text;
	const char delimiter = detectDelimiter(value);
	if (!hasDelimitedStructure(value, delimiter))
	{
		result.message = "No CSV or TSV data found";
		return result;
	}

	const std::vector<std::vector<std::string> > rows = parseDelimitedRows(value, delimiter);
	if (rows.empty())
	{
		result.message = "No CSV or TSV data found";
		return result;
	}

	const Table table = tableFromRows(rows);
	FormatResult formatted = formatTable(table, 0, 0);
	setResultFromFormat(result, formatted);
	result.ok = true;
	result.changed = true;
	return result;
}

EditResult createTable(int columns, int dataRows)
{
	EditResult result;
	if (columns < 1 || dataRows < 0)
	{
		result.message = "Invalid table size";
		return result;
	}

	const Table table = emptyTable(static_cast<std::size_t>(columns), static_cast<std::size_t>(dataRows));
	FormatResult formatted = formatTable(table, dataRows > 0 ? 2 : 0, 0);
	setResultFromFormat(result, formatted);
	result.ok = true;
	result.changed = true;
	return result;
}
}
