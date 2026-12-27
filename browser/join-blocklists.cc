/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * join-blocklists: a content-rule list that compile-blocklists has made, with fewer automata.
 *
 *   join-blocklists LIST...			each file is replaced
 *
 * WebKit makes many small automata out of a list (145 out of g4-patterns), and every address a
 * page asks for goes through all of them, one after the other, from its first character on. One
 * automaton that does the work of forty costs about as much as each of them did. WebKit joins
 * only those of up to 100 states, because it has to compile lists while someone waits; ours are
 * compiled when the package is built, so there's time for more.
 *
 * The rules stay the same: where A would be in the state a and B in b, the joined automaton is
 * in (a, b), and it has the actions of both. What is written is read again and held against what
 * was meant, state by state, before the file is replaced.
 *
 * The file is WebKit's: a head (ContentExtensionStore), then the JSON, the actions and three
 * parts of bytecode (DFABytecode.h), of which the first is for addresses. Its numbers are in the
 * byte order of the CPU it was made on. A version this doesn't know is left as it is.
 */
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

using std::string;
using std::vector;

static const unsigned VERSION = 21;	/* ContentExtensionStore::CurrentContentExtensionFileVersion */
static const size_t HEAD = 64;		/* the version (4 bytes), the sizes of five parts (8 each), the rest */
static const size_t MOST = 5000;	/* states; what has more is left alone */

/* An action is a number; the flags of one that has any (the kinds of loads it's for) stand in the upper half */
typedef vector<uint64_t> Actions;
static const uint64_t WITH_FLAGS = 1ull << 63;

/*
 * Where a state leads: by character, 0 being the end of the address; -1 if nothing more can come.
 * Once all automata of a list are read, by kind of character: characters that none of them tells
 * apart are one kind. That leaves about 50 instead of 256.
 */
static int kinds = 256;
static vector<uint8_t> kind_of;

struct State {
	std::array<int32_t, 256> next;
	Actions actions;
};
typedef vector<State> Automaton;	/* it begins in state 0 */

static const char *file;
static bool big_endian;

[[noreturn]] static void fail(const char *why)
{
	fprintf(stderr, "join-blocklists: %s: %s\n", file, why);
	exit(1);
}

/* ---- WebKit's numbers ---- */

static uint64_t get(const string &b, size_t at, unsigned n)
{
	uint64_t v = 0;
	if (at + n > b.size() || at + n < at)
		fail("it ends too early");
	for (unsigned i = 0; i < n; i++)
		v = v << 8 | (uint8_t)b[big_endian ? at + i : at + n - 1 - i];
	return v;
}

static void put(string &b, uint64_t v, unsigned n)
{
	for (unsigned i = 0; i < n; i++)
		b += (char)(v >> 8 * (big_endian ? n - 1 - i : i));
}

/* in the bytecode: 3 bytes are the lower two and then the third */
static uint32_t get_number(const string &b, size_t at, unsigned n)
{
	return n == 3 ? get(b, at, 2) | get(b, at + 2, 1) << 16 : get(b, at, n);
}

static void put_number(string &b, uint32_t v, unsigned n)
{
	if (n == 3) {
		put(b, v & 0xffff, 2);
		put(b, v >> 16 & 0xff, 1);
	} else {
		put(b, v, n);
	}
}

static int32_t get_distance(const string &b, size_t at, unsigned n)
{
	unsigned unused = 32 - 8 * n;
	return (int32_t)(get_number(b, at, n) << unused) >> unused;
}

static unsigned bytes_for(uint32_t v)
{
	return v < 1u << 8 ? 1 : v < 1u << 16 ? 2 : v < 1u << 24 ? 3 : 4;
}

/* ---- from bytecode ---- */

enum { CHECK, CHECK_CASE, TABLE, TABLE_CASE, RANGE, RANGE_CASE, ACTION, FLAGS_AND_ACTION = 8, END = 10, JUMP = 11 };

static int lower(int c)
{
	return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static void tidy(Actions &a)
{
	std::sort(a.begin(), a.end());
	a.erase(std::unique(a.begin(), a.end()), a.end());
}

/*
 * One automaton (with its length in front): for every place its jumps lead to, what WebKit's
 * interpreter would do there with each character.
 */
static Automaton read_automaton(const string &b)
{
	const int32_t OPEN = -2;
	Automaton all(1);
	std::unordered_map<size_t, int> state_at { { 4, 0 } };
	vector<size_t> places { 4 };

	for (size_t s = 0; s < places.size(); s++) {
		std::array<int32_t, 256> next;
		Actions actions;
		size_t at = places[s];
		bool looked = false;

		next.fill(OPEN);
		while (std::find(next.begin(), next.end(), OPEN) != next.end()) {
			uint8_t first = get(b, at, 1);
			int what = first & 15;
			unsigned size = (first >> 4 & 3) + 1;
			bool with_case = what & 1;
			auto take = [&](int c, size_t distance_at) {
				if (next[c] != OPEN)
					return;
				size_t to = at + get_distance(b, distance_at, size);
				if (to < 4 || to >= b.size())
					fail("a jump out of its automaton");
				auto [found, is_new] = state_at.try_emplace(to, (int)places.size());
				if (is_new) {
					places.push_back(to);
					all.emplace_back();
				}
				next[c] = found->second;
			};

			switch (what) {
			case CHECK: case CHECK_CASE:
				for (int c = 0; c < 256; c++)
					if ((with_case ? c : lower(c)) == (int)get(b, at + 1, 1))
						take(c, at + 2);
				at += 2 + size;
				break;
			case TABLE: case TABLE_CASE: case RANGE: case RANGE_CASE: {
				int low = get(b, at + 1, 1), high = get(b, at + 2, 1);
				bool table = what == TABLE || what == TABLE_CASE;
				if (high < low)
					fail("a range from high to low");
				for (int c = 0; c < 256; c++) {
					int v = with_case ? c : lower(c);
					if (v >= low && v <= high)
						take(c, at + 3 + (table ? size * (v - low) : 0));
				}
				at += 3 + size * (table ? high - low + 1 : 1);
				break;
			}
			case ACTION: case FLAGS_AND_ACTION: {
				unsigned f = what == ACTION ? 0 : size, a = (first >> 6) + 1;
				if (looked || f > 3)
					fail("an action that isn't as expected");
				actions.push_back((f ? WITH_FLAGS | (uint64_t)get_number(b, at + 1, f) << 32 : 0)
					| get_number(b, at + 1 + f, a));
				at += 1 + f + a;
				continue;
			}
			case JUMP:	/* for every other character, but not for the end */
				for (int c = 1; c < 256; c++)
					take(c, at + 1);
				std::replace(next.begin(), next.end(), OPEN, -1);
				break;
			case END:
				std::replace(next.begin(), next.end(), OPEN, -1);
				break;
			default:
				fail("an instruction this doesn't know");
			}
			looked = true;
		}
		tidy(actions);
		all[s].next = next;
		all[s].actions = std::move(actions);
	}
	return all;
}

/* ---- joining ---- */

static void to_kinds(vector<Automaton> &list)
{
	std::map<vector<int32_t>, int> columns;
	vector<int> first;

	kind_of.assign(256, 0);
	for (int c = 0; c < 256; c++) {
		vector<int32_t> column;
		for (auto &a : list)
			for (auto &s : a)
				column.push_back(s.next[c]);
		auto [found, is_new] = columns.try_emplace(std::move(column), (int)first.size());
		if (is_new)
			first.push_back(c);
		kind_of[c] = found->second;
	}
	kinds = first.size();
	for (auto &a : list)
		for (auto &s : a)
			for (int k = 0; k < kinds; k++)
				s.next[k] = s.next[first[k]];	/* first[k] >= k */
}

static void to_characters(Automaton &a)
{
	for (auto &s : a) {
		auto next = s.next;
		for (int c = 0; c < 256; c++)
			s.next[c] = next[kind_of[c]];
	}
}

/* The same with as few states as can be: those that can't be told apart become one */
static Automaton smallest(const Automaton &a)
{
	vector<int> group(a.size());
	std::map<Actions, int> by_actions;
	for (size_t i = 0; i < a.size(); i++)
		group[i] = by_actions.try_emplace(a[i].actions, (int)by_actions.size()).first->second;

	for (size_t groups = by_actions.size();;) {
		std::unordered_map<string, int> found;
		vector<int> finer(a.size());
		for (size_t i = 0; i < a.size(); i++) {
			int32_t v[257];
			for (int k = 0; k < kinds; k++)
				v[k] = a[i].next[k] < 0 ? -1 : group[a[i].next[k]];
			v[kinds] = group[i];
			finer[i] = found.try_emplace(string((char *)v, (kinds + 1) * sizeof *v), (int)found.size()).first->second;
		}
		group = std::move(finer);
		if (found.size() == groups)
			break;
		groups = found.size();
	}

	/* one state of each group; those that never lead to an action are left out */
	vector<int> of(a.size(), -1);
	vector<char> leads(a.size());
	for (size_t i = a.size(); i--;)
		of[group[i]] = i;
	for (bool more = true; more;) {
		more = false;
		for (size_t g = 0; g < of.size() && of[g] >= 0; g++) {
			if (leads[g])
				continue;
			const State &s = a[of[g]];
			leads[g] = !s.actions.empty();
			for (int k = 0; k < kinds && !leads[g]; k++)
				leads[g] = s.next[k] >= 0 && leads[group[s.next[k]]];
			more |= leads[g];
		}
	}

	vector<int> number(a.size(), -1), order { group[0] };
	Automaton r;
	number[group[0]] = 0;
	for (size_t i = 0; i < order.size(); i++) {
		State s = a[of[order[i]]];
		for (int k = 0; k < kinds; k++) {
			int g = s.next[k] < 0 ? -1 : group[s.next[k]];
			if (g >= 0 && !leads[g])
				g = -1;
			if (g >= 0 && number[g] < 0) {
				number[g] = order.size();
				order.push_back(g);
			}
			s.next[k] = g < 0 ? -1 : number[g];
		}
		r.push_back(std::move(s));
	}
	return r;
}

static uint64_t pair_of(int a, int b)
{
	return (uint64_t)(uint32_t)a << 32 | (uint32_t)b;
}

/* Both at once. Empty if that takes more than so many states */
static Automaton both(const Automaton &a, const Automaton &b, size_t most)
{
	Automaton r;
	std::unordered_map<uint64_t, int> numbers { { pair_of(0, 0), 0 } };
	vector<std::pair<int, int>> pairs { { 0, 0 } };

	for (size_t i = 0; i < pairs.size(); i++) {
		auto [x, y] = pairs[i];
		State s;
		if (pairs.size() > most)
			return { };
		for (int k = 0; k < kinds; k++) {
			int to_x = x < 0 ? -1 : a[x].next[k], to_y = y < 0 ? -1 : b[y].next[k];
			if (to_x < 0 && to_y < 0) {
				s.next[k] = -1;
				continue;
			}
			auto [found, is_new] = numbers.try_emplace(pair_of(to_x, to_y), (int)pairs.size());
			if (is_new)
				pairs.push_back({ to_x, to_y });
			s.next[k] = found->second;
		}
		if (x >= 0)
			s.actions = a[x].actions;
		if (y >= 0)
			s.actions.insert(s.actions.end(), b[y].actions.begin(), b[y].actions.end());
		tidy(s.actions);
		r.push_back(std::move(s));
	}
	return r;
}

/* Do both do the same with every address? (by character) */
static bool same(const Automaton &a, const Automaton &b)
{
	std::unordered_map<uint64_t, bool> seen;
	vector<std::pair<int, int>> open { { 0, 0 } };

	while (!open.empty()) {
		auto [x, y] = open.back();
		open.pop_back();
		if (!seen.try_emplace(pair_of(x, y), true).second)
			continue;
		if (a[x].actions != b[y].actions)
			return false;
		for (int c = 0; c < 256; c++) {
			int to_x = a[x].next[c], to_y = b[y].next[c];
			if ((to_x < 0) != (to_y < 0))
				return false;
			if (to_x >= 0)
				open.push_back({ to_x, to_y });
		}
	}
	return true;
}

/* ---- to bytecode ---- */

struct Instruction {
	int what, low, high;
	vector<int> to;		/* the states it leads to */
	uint64_t action;
	unsigned size;		/* of its distances, in bytes */
	size_t at;

	size_t length() const
	{
		switch (what) {
		case CHECK: case CHECK_CASE: return 2 + size;
		case ACTION: return 1 + bytes_for(action);
		case FLAGS_AND_ACTION: return 1 + bytes_for(action >> 32) + bytes_for(action);
		case JUMP: return 1 + size;
		case END: return 1;
		default: return 3 + size * to.size();
		}
	}
};

static void add_state(vector<Instruction> &code, const State &s)
{
	const int DONE = -3;
	auto next = s.next;
	int with_case = 0, rest = -1, times = 0;
	bool some_lead_nowhere = false;
	std::map<int, int> count;
	vector<Instruction> looks;

	for (uint64_t a : s.actions)
		code.push_back({ a & WITH_FLAGS ? FLAGS_AND_ACTION : ACTION, 0, 0, { }, a & ~WITH_FLAGS, 1, 0 });

	for (int c = 'A'; c <= 'Z'; c++)
		with_case |= next[c] != next[lower(c)];
	for (int c = 'A'; c <= 'Z' && !with_case; c++)
		next[c] = DONE;			/* the small letter stands for both */

	/*
	 * Where most characters lead is said last, by a jump. It takes every character that's left,
	 * so there can't be one if some lead nowhere: those are what's left then.
	 */
	for (int c = 1; c < 256; c++) {
		if (next[c] == DONE)
			continue;
		some_lead_nowhere |= next[c] < 0;
		if (++count[next[c]] > times) {
			times = count[next[c]];
			rest = next[c];
		}
	}
	if (some_lead_nowhere)
		rest = -1;
	auto named = [&](int c) {
		return c < 256 && next[c] != DONE && next[c] != (c ? rest : -1);
	};

	for (int c = 0; c < 256; c++) {
		int same_to = c, last = c, changes = 0;
		if (!named(c))
			continue;
		while (named(same_to + 1) && next[same_to + 1] == next[c])
			same_to++;
		for (; named(last + 1); last++)
			changes += next[last + 1] != next[last];
		if (changes > 1 && last - c > 2) {
			looks.push_back({ TABLE + with_case, c, last, vector<int>(next.begin() + c, next.begin() + last + 1), 0, 1, 0 });
			c = last;
		} else {
			looks.push_back({ (same_to > c ? RANGE : CHECK) + with_case, c, same_to, { next[c] }, 0, 1, 0 });
			c = same_to;
		}
	}
	/* what takes the most characters is asked first */
	std::stable_sort(looks.begin(), looks.end(), [](auto &a, auto &b) { return a.high - a.low > b.high - b.low; });
	code.insert(code.end(), looks.begin(), looks.end());
	code.push_back({ rest < 0 ? END : JUMP, 0, 0, rest < 0 ? vector<int>() : vector<int> { rest }, 0, 1, 0 });
}

static string write_automaton(const Automaton &a)
{
	vector<Instruction> code;
	vector<size_t> first;
	string b;

	for (auto &s : a) {
		first.push_back(code.size());
		add_state(code, s);
	}
	auto distance = [&](const Instruction &i, int state) {
		return (int64_t)code[first[state]].at - (int64_t)i.at;
	};

	/* distances of one byte, and longer where that isn't enough, until all fit */
	for (bool again = true; again;) {
		size_t at = 4;
		again = false;
		for (auto &i : code) {
			i.at = at;
			at += i.length();
		}
		for (auto &i : code) {
			for (int to : i.to) {
				while (i.size < 4 && distance(i, to) >> (8 * i.size - 1) != 0 && distance(i, to) >> (8 * i.size - 1) != -1) {
					i.size++;
					again = true;
				}
			}
		}
		if (!again)
			put(b, at, 4);
	}

	for (auto &i : code) {
		unsigned flags = bytes_for(i.action >> 32), action = bytes_for(i.action);
		switch (i.what) {
		case ACTION:
			b += (char)(i.what | (action - 1) << 6);
			put_number(b, i.action, action);
			break;
		case FLAGS_AND_ACTION:
			b += (char)(i.what | (flags - 1) << 4 | (action - 1) << 6);
			put_number(b, i.action >> 32, flags);
			put_number(b, i.action, action);
			break;
		default:
			b += (char)(i.what | (i.what == END ? 0 : (i.size - 1) << 4));
			if (i.what < JUMP && i.what != END)
				b += (char)i.low;
			if (i.what >= TABLE && i.what <= RANGE_CASE)
				b += (char)i.high;
			for (int to : i.to)
				put_number(b, (uint32_t)distance(i, to), i.size);
		}
	}
	return b;
}

/* ---- a list ---- */

struct Joined {
	Automaton automaton;
	size_t apart;		/* how many states its parts have apart */
	int parts;
	string code;		/* of the only one */
};

static string join(const string &bytecode)
{
	vector<string> parts;
	vector<Automaton> small;
	vector<string> code;
	vector<Joined> joined;
	vector<int> order;
	string out;

	for (size_t at = 0; at < bytecode.size();) {
		size_t n = get(bytecode, at, 4);
		if (n < 5 || n > bytecode.size() - at)
			fail("an automaton's length");
		parts.push_back(bytecode.substr(at, n));
		at += n;
	}
	if (parts.empty())
		return bytecode;

	/* WebKit wants the first to be the one with the rules for every address, so that stays as it is */
	out = parts[0];
	for (size_t i = 1; i < parts.size(); i++) {
		Automaton a;
		if (parts[i].size() < MOST * 50)
			a = read_automaton(parts[i]);
		if (a.empty() || a.size() > MOST) {
			out += parts[i];
			continue;
		}
		order.push_back(small.size());
		small.push_back(std::move(a));
		code.push_back(parts[i]);
	}
	size_t left = parts.size() - small.size();

	to_kinds(small);
	for (auto &a : small)
		a = smallest(a);
	std::stable_sort(order.begin(), order.end(), [&](int x, int y) { return small[x].size() < small[y].size(); });
	for (int i : order) {
		size_t mine = small[i].size();
		bool in = false;
		for (auto &j : joined) {
			/* half as many again as apart, at most: some rules multiply each other's states */
			size_t may = std::min(MOST, (j.apart + mine) * 3 / 2 + 100);
			if (j.automaton.size() + mine / 2 > may)
				continue;
			Automaton t = both(j.automaton, small[i], may * 2);
			if (!t.empty())
				t = smallest(t);
			if (t.empty() || t.size() > may)
				continue;
			j.automaton = std::move(t);
			j.apart += mine;
			j.parts++;
			in = true;
			break;
		}
		if (!in)
			joined.push_back({ small[i], mine, 1, code[i] });
	}
	for (auto &j : joined) {
		if (j.parts > 1) {
			to_characters(j.automaton);
			j.code = write_automaton(j.automaton);
			if (get(j.code, 0, 4) != j.code.size() || !same(read_automaton(j.code), j.automaton))
				fail("what was written isn't what was meant");
		}
		out += j.code;
	}
	printf("%s: %zu automata, %zu bytes -> %zu, %zu bytes\n", file, parts.size(), bytecode.size(),
		left + joined.size(), out.size());
	return out;
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: join-blocklists LIST...\n");
		return 2;
	}
	for (int i = 1; i < argc; i++) {
		string f, t;
		char buf[65536];
		size_t n;
		file = argv[i];
		FILE *in = fopen(file, "rb");
		if (!in)
			fail("can't be read");
		while ((n = fread(buf, 1, sizeof buf, in)) > 0)
			f.append(buf, n);
		fclose(in);

		big_endian = true;
		if (f.size() >= HEAD && get(f, 0, 4) != VERSION)
			big_endian = false;
		if (f.size() < HEAD || get(f, 0, 4) != VERSION) {
			printf("%s: not a list of version %u, left as it is\n", file, VERSION);
			continue;
		}
		uint64_t part[5], all = HEAD;
		for (int p = 0; p < 5; p++) {
			part[p] = get(f, 4 + 8 * p, 8);
			all += part[p];
		}
		if (all != f.size())
			fail("its parts don't add up");
		size_t at = HEAD + part[0] + part[1];
		string addresses = join(f.substr(at, part[2])), size;
		put(size, addresses.size(), 8);
		f = f.substr(0, 20) + size + f.substr(28, at - 28) + addresses + f.substr(at + part[2]);

		t = string(file) + ".new";
		FILE *o = fopen(t.c_str(), "wb");
		if (!o || fwrite(f.data(), 1, f.size(), o) != f.size() || fclose(o) || rename(t.c_str(), file))
			fail("can't be written");
	}
	return 0;
}
