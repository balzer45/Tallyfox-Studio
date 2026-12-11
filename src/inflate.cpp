/*
 * Tallyfox Studio - raw DEFLATE decoder, after Mark Adler's public-domain "puff"
 */
#include "inflate.hpp"

namespace {

struct Huffman {
	short count[16] = {};
	short symbol[288] = {};
};

struct State {
	const unsigned char *in = nullptr;
	qint64 inLen = 0, inPos = 0;
	unsigned bitBuf = 0;
	int bitCnt = 0;
	QByteArray out;
	qint64 maxSize = 0;
};

struct Error {};

int bits(State &s, int need)
{
	long val = s.bitBuf;
	while (s.bitCnt < need) {
		if (s.inPos >= s.inLen)
			throw Error();
		val |= (long)s.in[s.inPos++] << s.bitCnt;
		s.bitCnt += 8;
	}
	s.bitBuf = (unsigned)(val >> need);
	s.bitCnt -= need;
	return (int)(val & ((1L << need) - 1));
}

void stored(State &s)
{
	s.bitBuf = 0;
	s.bitCnt = 0;
	if (s.inPos + 4 > s.inLen)
		throw Error();
	unsigned len = s.in[s.inPos] | (s.in[s.inPos + 1] << 8);
	unsigned nlen = s.in[s.inPos + 2] | (s.in[s.inPos + 3] << 8);
	s.inPos += 4;
	if (len != (~nlen & 0xffff) || s.inPos + len > s.inLen)
		throw Error();
	if (s.out.size() + len > s.maxSize)
		throw Error();
	s.out.append(reinterpret_cast<const char *>(s.in + s.inPos), (qsizetype)len);
	s.inPos += len;
}

int decode(State &s, const Huffman &h)
{
	int code = 0, first = 0, index = 0;
	for (int len = 1; len < 16; len++) {
		code |= bits(s, 1);
		const int count = h.count[len];
		if (code - count < first)
			return h.symbol[index + (code - first)];
		index += count;
		first += count;
		first <<= 1;
		code <<= 1;
	}
	throw Error();
}

int construct(Huffman &h, const short *length, int n)
{
	for (int len = 0; len < 16; len++)
		h.count[len] = 0;
	for (int sym = 0; sym < n; sym++)
		h.count[length[sym]]++;
	if (h.count[0] == n)
		return 0;
	int left = 1;
	for (int len = 1; len < 16; len++) {
		left <<= 1;
		left -= h.count[len];
		if (left < 0)
			return left;
	}
	short offs[16];
	offs[1] = 0;
	for (int len = 1; len < 15; len++)
		offs[len + 1] = (short)(offs[len] + h.count[len]);
	for (int sym = 0; sym < n; sym++)
		if (length[sym] != 0)
			h.symbol[offs[length[sym]]++] = (short)sym;
	return left;
}

void codes(State &s, const Huffman &lencode, const Huffman &distcode)
{
	static const short lbase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
					31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
	static const short lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
				       2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
	static const short dbase[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
					193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
	static const short dext[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
				       6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
	for (;;) {
		int symbol = decode(s, lencode);
		if (symbol < 256) {
			if (s.out.size() >= s.maxSize)
				throw Error();
			s.out.append((char)symbol);
		} else if (symbol > 256) {
			symbol -= 257;
			if (symbol >= 29)
				throw Error();
			const int len = lbase[symbol] + bits(s, lext[symbol]);
			const int dsym = decode(s, distcode);
			if (dsym < 0 || dsym >= 30)
				throw Error();
			const qint64 dist = dbase[dsym] + bits(s, dext[dsym]);
			if (dist > s.out.size() || s.out.size() + len > s.maxSize)
				throw Error();
			const qint64 from = s.out.size() - dist;
			for (int i = 0; i < len; i++)
				s.out.append(s.out.at((qsizetype)(from + i))); /* may overlap */
		} else {
			return;
		}
	}
}

void fixedBlock(State &s)
{
	static Huffman lencode, distcode;
	static bool built = false;
	if (!built) {
		short lengths[288];
		int sym = 0;
		for (; sym < 144; sym++)
			lengths[sym] = 8;
		for (; sym < 256; sym++)
			lengths[sym] = 9;
		for (; sym < 280; sym++)
			lengths[sym] = 7;
		for (; sym < 288; sym++)
			lengths[sym] = 8;
		construct(lencode, lengths, 288);
		for (sym = 0; sym < 30; sym++)
			lengths[sym] = 5;
		construct(distcode, lengths, 30);
		built = true;
	}
	codes(s, lencode, distcode);
}

void dynamicBlock(State &s)
{
	static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
	short lengths[320] = {};
	const int nlen = bits(s, 5) + 257;
	const int ndist = bits(s, 5) + 1;
	const int ncode = bits(s, 4) + 4;
	if (nlen > 286 || ndist > 30)
		throw Error();
	int index = 0;
	for (; index < ncode; index++)
		lengths[order[index]] = (short)bits(s, 3);
	for (; index < 19; index++)
		lengths[order[index]] = 0;
	Huffman lencode, distcode;
	if (construct(lencode, lengths, 19) != 0)
		throw Error();
	index = 0;
	while (index < nlen + ndist) {
		int symbol = decode(s, lencode);
		if (symbol < 16) {
			lengths[index++] = (short)symbol;
		} else {
			int len = 0;
			if (symbol == 16) {
				if (index == 0)
					throw Error();
				len = lengths[index - 1];
				symbol = 3 + bits(s, 2);
			} else if (symbol == 17) {
				symbol = 3 + bits(s, 3);
			} else {
				symbol = 11 + bits(s, 7);
			}
			if (index + symbol > nlen + ndist)
				throw Error();
			while (symbol--)
				lengths[index++] = (short)len;
		}
	}
	if (lengths[256] == 0)
		throw Error();
	const int err = construct(lencode, lengths, nlen);
	if (err < 0 || (err > 0 && nlen - lencode.count[0] != 1))
		throw Error();
	const int derr = construct(distcode, lengths + nlen, ndist);
	if (derr < 0 || (derr > 0 && ndist - distcode.count[0] != 1))
		throw Error();
	codes(s, lencode, distcode);
}

} // namespace

QByteArray Inflate::raw(const QByteArray &in, qint64 expectedSize, qint64 maxSize)
{
	State s;
	s.in = reinterpret_cast<const unsigned char *>(in.constData());
	s.inLen = in.size();
	s.maxSize = maxSize;
	if (expectedSize > 0 && expectedSize <= maxSize)
		s.out.reserve((qsizetype)expectedSize);
	try {
		int last;
		do {
			last = bits(s, 1);
			const int type = bits(s, 2);
			if (type == 0)
				stored(s);
			else if (type == 1)
				fixedBlock(s);
			else if (type == 2)
				dynamicBlock(s);
			else
				return {};
		} while (!last);
	} catch (const Error &) {
		return {};
	}
	return s.out;
}
