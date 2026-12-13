#include "util.h"

#include <cstdarg>
#include <vector>

void Die(const std::string &message)
{
	std::fprintf(stderr, "eqsim: %s\n", message.c_str());
	std::exit(2);
}

static uint64_t SplitMix(uint64_t &x)
{
	uint64_t z = (x += 0x9e3779b97f4a7c15ULL);
	z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
	z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
	return z ^ (z >> 31);
}

Prng::Prng(uint64_t seed)
{
	for (uint64_t &s : s_)
		s = SplitMix(seed);
}

static uint64_t Rotl(uint64_t x, int k)
{
	return (x << k) | (x >> (64 - k));
}

uint64_t Prng::Next()
{
	uint64_t result = Rotl(s_[1] * 5, 7) * 9;
	uint64_t t = s_[1] << 17;
	s_[2] ^= s_[0];
	s_[3] ^= s_[1];
	s_[1] ^= s_[2];
	s_[0] ^= s_[3];
	s_[2] ^= t;
	s_[3] = Rotl(s_[3], 45);
	return result;
}

uint64_t Prng::Below(uint64_t bound)
{
	SIM_ASSERT(bound > 0);
	// Lemire's multiply-shift is overkill here; modulo bias is irrelevant
	// for test generation but must be deterministic, which this is.
	return Next() % bound;
}

int64_t Prng::Range(int64_t lo, int64_t hi)
{
	SIM_ASSERT(lo <= hi);
	return lo + static_cast<int64_t>(Below(static_cast<uint64_t>(hi - lo) + 1));
}

double Prng::Unit()
{
	return static_cast<double>(Next() >> 11) * (1.0 / 9007199254740992.0);
}

bool Prng::Chance(double p)
{
	return p > 0 && Unit() < p;
}

void Fnv64::Add(const void *data, size_t length)
{
	const auto *p = static_cast<const unsigned char *>(data);
	for (size_t i = 0; i < length; i++) {
		hash_ ^= p[i];
		hash_ *= 0x100000001b3ULL;
	}
}

std::string Format(const char *fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	va_list copy;
	va_copy(copy, args);
	int n = std::vsnprintf(nullptr, 0, fmt, copy);
	va_end(copy);
	std::vector<char> buf(static_cast<size_t>(n) + 1);
	std::vsnprintf(buf.data(), buf.size(), fmt, args);
	va_end(args);
	return std::string(buf.data(), static_cast<size_t>(n));
}
