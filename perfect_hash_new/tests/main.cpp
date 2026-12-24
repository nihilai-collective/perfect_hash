#include <perfect_hash_new>

#include <cstdio>
#include <random>
#include <string>
#include <sys/mman.h>
#include <unordered_map>
#include <vector>

template<uint64_t count> struct key_list {
	std::array<std::string_view, count> keys;
	std::array<int32_t, count> values{};

	consteval key_list(std::array<std::string_view, count> newKeys) : keys{ newKeys } {
		for (uint64_t x{ 0 }; x < count; ++x) {
			values[x] = static_cast<int32_t>(x);
		}
	}
};

template<typename... arg_types> consteval auto makeList(arg_types... args) {
	return key_list<sizeof...(arg_types)>{ std::array<std::string_view, sizeof...(arg_types)>{ args... } };
}

using namespace std::string_view_literals;

static constexpr auto protocols = makeList("http"sv, "https"sv, "ftp"sv, "ws"sv, "wss"sv, "file"sv);
static constexpr auto letters	= makeList("a"sv, "b"sv, "c"sv, "z"sv, "\0"sv);
static constexpr auto ranged	= makeList("b"sv, "a"sv, "d"sv, "c"sv);
static constexpr auto topBytes	= makeList("\xFE"sv, "\xFF"sv);
static constexpr auto fronts	= makeList("do"sv, "case"sv, "char"sv, "a\0"sv, "bool"sv);
static constexpr auto fronts2	= makeList("do"sv, "case"sv, "char"sv, "double"sv, "bool"sv);
static constexpr auto shorts	= makeList("a"sv, "ab"sv, "abc"sv, "abcd"sv, "abcde"sv, "abcdefgh"sv);
static constexpr auto nuls		= makeList("a"sv, "a\0"sv, "a\0\0"sv, "\0"sv, "\0\0"sv, "b\0c"sv);
static constexpr auto tight		= makeList("ab"sv, "abc"sv, "abcd"sv, "zz"sv);
static constexpr auto eights	= makeList("abcdefgh"sv, "abcdefghi"sv, "abcdefghijklmnop"sv, "12345678"sv);
static constexpr auto headers	= makeList("Accept"sv, "Accept-Encoding"sv, "Authorization"sv, "Cache-Control"sv, "Connection"sv, "Via"sv, "Content-Type"sv, "Cookie"sv, "Host"sv, "TE"sv,
	  "Content-Encoding"sv, "Content-Language"sv, "Content-Location"sv, "Proxy-Authenticate"sv, "Proxy-Authorization"sv);
static constexpr auto longs		= makeList("java.util.concurrent.ConcurrentHashMap"sv, "java.util.concurrent.atomic.AtomicLong"sv, "org.springframework.context.ApplicationContext"sv,
		"com.fasterxml.jackson.databind.ObjectMapper"sv, "java.util.concurrent.TimeUnit"sv, "java.nio.charset.StandardCharsets"sv);
static constexpr auto zeros		= makeList("\0\0\0"sv, "abc"sv, "ab"sv, "q"sv, "hello"sv);
static constexpr auto mediums	= makeList("a"sv, "abcdefghijk"sv, "abcdefghijX"sv, "zq"sv, "\0\0"sv, "abcdefghijklmno"sv);
static constexpr auto spread	= makeList("abcdefghijklmnop"sv, "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz"sv);
static constexpr auto types		= makeList("text/html"sv, "text/plain"sv, "text/css"sv, "application/json"sv, "application/xml"sv, "application/pdf"sv, "application/zip"sv, "image/png"sv, "image/jpeg"sv,
		"image/gif"sv, "image/webp"sv, "audio/mpeg"sv, "video/mp4"sv, "font/woff2"sv, "font/woff"sv);
static constexpr auto single	= makeList("only"sv);

struct guarded_page {
	char* end{};

	guarded_page() {
		char* base{ static_cast<char*>(mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0)) };
		mprotect(base + 4096, 4096, PROT_NONE);
		end = base + 4096;
	}
};

static guarded_page page{};
static uint64_t failures{};
static uint64_t checks{};

template<const auto& list> struct tester {
	static constexpr auto subject = perfect_hash_new::make_map_from<list.keys, list.values>();
	static inline std::unordered_map<std::string, int32_t> reference{};

	static void check(const std::string& key) {
		const auto found = reference.find(key);
		char* atEnd{ page.end - key.size() };
		std::memcpy(atEnd, key.data(), key.size());
		char noisy[256];
		std::memset(noisy, 'a', sizeof(noisy));
		std::memcpy(noisy + 64, key.data(), key.size());
		for (const std::string_view view: { std::string_view{ atEnd, key.size() }, std::string_view{ noisy + 64, key.size() } }) {
			const auto result = subject.lookup(view);
			++checks;
			if (result.has_value() != (found != reference.end()) || (result && *result != found->second)) {
				++failures;
				std::printf("FAIL %s length %zu '%s'\n", subject.algorithm_description().c_str(), key.size(), key.c_str());
			}
		}
	}

	static void impl(const char* name) {
		std::printf("%-10s %s\n", name, subject.algorithm_description().c_str());
		static_assert(subject.lookup(list.keys[0]).has_value());
		for (uint64_t x{ 0 }; x < list.keys.size(); ++x) {
			reference[std::string{ list.keys[x] }] = list.values[x];
		}
		if (subject.lookup(std::string_view{}).has_value()) {
			++failures;
			std::printf("FAIL null view\n");
		}
		std::mt19937_64 random{ 42 };
		for (const std::string_view keyView: list.keys) {
			const std::string key{ keyView };
			for (uint64_t length{ 0 }; length <= key.size(); ++length) {
				check(key.substr(0, length));
				check(key.substr(length));
			}
			for (uint64_t head{ 1 }; head <= key.size(); ++head) {
				for (uint64_t tail{ 1 }; tail <= key.size(); ++tail) {
					check(key.substr(0, head) + key.substr(key.size() - tail));
				}
			}
			for (const char suffix: { '\0', 'a', '\xFF' }) {
				std::string grown{ key };
				for (uint64_t x{ 0 }; x < 70; ++x) {
					grown += suffix;
					check(grown);
				}
			}
			for (uint64_t x{ 0 }; x < key.size(); ++x) {
				for (uint32_t bit{ 0 }; bit < 256; ++bit) {
					std::string changed{ key };
					changed[x] = static_cast<char>(bit);
					check(changed);
				}
			}
		}
		for (uint32_t value{ 0 }; value < 256; ++value) {
			for (uint64_t length{ 1 }; length < 80; ++length) {
				check(std::string(length, static_cast<char>(value)));
			}
		}
		for (uint64_t x{ 0 }; x < 300000; ++x) {
			std::string key(random() % 24, '\0');
			for (char& value: key) {
				value = static_cast<char>(random() % 3 == 0 ? 0 : 'a' + random() % 4);
			}
			check(key);
		}
	}
};

int32_t main() {
	tester<protocols>::impl("protocols");
	tester<letters>::impl("letters");
	tester<ranged>::impl("ranged");
	tester<topBytes>::impl("topBytes");
	tester<shorts>::impl("shorts");
	tester<fronts>::impl("fronts");
	tester<fronts2>::impl("fronts2");
	tester<nuls>::impl("nuls");
	tester<tight>::impl("tight");
	tester<eights>::impl("eights");
	tester<headers>::impl("headers");
	tester<longs>::impl("longs");
	tester<types>::impl("types");
	tester<single>::impl("single");
	tester<spread>::impl("spread");
	tester<zeros>::impl("zeros");
	tester<mediums>::impl("mediums");
	std::printf("%llu checks, %llu failures\n", static_cast<unsigned long long>(checks), static_cast<unsigned long long>(failures));
	return failures == 0 ? 0 : 1;
}
