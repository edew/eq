// util.h -- small helpers shared by the simulator: assertions, PRNG, hashing.

#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

// Assertions stay on in every build: the simulator is a test tool.
#define SIM_ASSERT(cond)                                                    \
	do {                                                                    \
		if (!(cond)) {                                                      \
			std::fprintf(stderr, "eqsim: assertion failed: %s (%s:%d)\n",   \
			             #cond, __FILE__, __LINE__);                        \
			std::abort();                                                   \
		}                                                                   \
	} while (0)

[[noreturn]] void Die(const std::string &message);

// xoshiro256** seeded through splitmix64: fast, and identical everywhere.
class Prng {
public:
	explicit Prng(uint64_t seed);
	uint64_t Next();
	// Uniform in [0, bound). bound > 0.
	uint64_t Below(uint64_t bound);
	// Uniform in [lo, hi]. lo <= hi.
	int64_t Range(int64_t lo, int64_t hi);
	// True with probability p.
	bool Chance(double p);
	double Unit();	// [0, 1)

private:
	uint64_t s_[4];
};

// FNV-1a, 64-bit, streaming.
class Fnv64 {
public:
	void Add(const void *data, size_t length);
	uint64_t Value() const { return hash_; }

private:
	uint64_t hash_ = 0xcbf29ce484222325ULL;
};

std::string Format(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
