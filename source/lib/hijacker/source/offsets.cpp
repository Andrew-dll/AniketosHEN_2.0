#include "offsets.hpp"

extern "C"
{
	#include <stdint.h>
	#include <sys/types.h>
	#include <sys/sysctl.h>
}

namespace {

constexpr uint32_t VERSION_MASK = 0xffff0000;

constexpr uint32_t V100 = 0x1000000;
constexpr uint32_t V101 = 0x1010000;
constexpr uint32_t V102 = 0x1020000;
constexpr uint32_t V105 = 0x1050000;
constexpr uint32_t V110 = 0x1100000;
constexpr uint32_t V111 = 0x1110000;
constexpr uint32_t V112 = 0x1120000;
constexpr uint32_t V113 = 0x1130000;
constexpr uint32_t V114 = 0x1140000;
constexpr uint32_t V200 = 0x2000000;
constexpr uint32_t V220 = 0x2200000;
constexpr uint32_t V225 = 0x2250000;
constexpr uint32_t V226 = 0x2260000;
constexpr uint32_t V230 = 0x2300000;
constexpr uint32_t V250 = 0x2500000;
constexpr uint32_t V270 = 0x2700000;
constexpr uint32_t V300 = 0x3000000;
constexpr uint32_t V310 = 0x3100000;
constexpr uint32_t V320 = 0x3200000;
constexpr uint32_t V321 = 0x3210000;
constexpr uint32_t V400 = 0x4000000;
constexpr uint32_t V402 = 0x4020000;
constexpr uint32_t V403 = 0x4030000;
constexpr uint32_t V450 = 0x4500000;
constexpr uint32_t V451 = 0x4510000;
constexpr uint32_t V500 = 0x5000000;
constexpr uint32_t V502 = 0x5020000;
constexpr uint32_t V510 = 0x5100000;
constexpr uint32_t V550 = 0x5500000;
constexpr uint32_t V600 = 0x6000000;
constexpr uint32_t V602 = 0x6020000;
constexpr uint32_t V650 = 0x6500000;
constexpr uint32_t V700 = 0x7000000;
constexpr uint32_t V701 = 0x7010000;
constexpr uint32_t V720 = 0x7200000;
constexpr uint32_t V740 = 0x7400000;
constexpr uint32_t V760 = 0x7600000;
constexpr uint32_t V761 = 0x7610000;
constexpr uint32_t V800 = 0x8000000;
constexpr uint32_t V820 = 0x8200000;
constexpr uint32_t V840 = 0x8400000;
constexpr uint32_t V860 = 0x8600000;
constexpr uint32_t V900 = 0x9000000;
constexpr uint32_t V905 = 0x9050000;
constexpr uint32_t V920 = 0x9200000;
constexpr uint32_t V940 = 0x9400000;
constexpr uint32_t V960 = 0x9600000;
constexpr uint32_t V1000 = 0x10000000;
constexpr uint32_t V1001 = 0x10010000;
constexpr uint32_t V1020 = 0x10200000;
constexpr uint32_t V1040 = 0x10400000;
constexpr uint32_t V1060 = 0x10600000;
constexpr uint32_t V1100 = 0x11000000;
constexpr uint32_t V1120 = 0x11200000;
constexpr uint32_t V1140 = 0x11400000;
constexpr uint32_t V1160 = 0x11600000;
constexpr uint32_t V1200 = 0x12000000;
constexpr uint32_t V1202 = 0x12020000;
constexpr uint32_t V1220 = 0x12200000;
constexpr uint32_t V1240 = 0x12400000;
constexpr uint32_t V1260 = 0x12600000;
constexpr uint32_t V1270 = 0x12700000;
constexpr uint32_t V1300 = 0x13000000;
constexpr uint32_t V1320 = 0x13200000;
constexpr uint32_t V1340 = 0x13400000;
constexpr uint32_t V1342 = 0x13420000;
constexpr uint32_t V1360 = 0x13600000;
constexpr uint32_t V1400 = 0x14000000;
constexpr uint32_t V1410 = 0x14100000;
constexpr uint32_t V1420 = 0x14200000;
constexpr uint32_t V1422 = 0x14220000;
constexpr uint32_t V1423 = 0x14230000;
constexpr uint32_t V1440 = 0x14400000;
constexpr uint32_t V1442 = 0x14420000;

constexpr size_t INVALID_OFFSET = static_cast<size_t>(-1);

struct FirmwareInfo {
	size_t allproc;
	size_t securityFlags;
	size_t qaFlags;
	size_t utokenFlags;
	size_t rootVnode;
};

constexpr FirmwareInfo INVALID_FIRMWARE_INFO{
	INVALID_OFFSET, INVALID_OFFSET, INVALID_OFFSET, INVALID_OFFSET, INVALID_OFFSET
};

FirmwareInfo getFirmwareInfo(uint32_t version) {
	switch (version & VERSION_MASK) {
		case V100: case V101: case V102: case V105:
		case V110: case V111: case V112: case V113:
		case V114:
			return {0x26D1C18, 0x6241074, 0x6241098, 0x6646710, 0x6565540};
		case V200: case V220: case V225: case V226:
		case V230: case V250: case V270:
			return {0x2701C28, 0x63E1274, 0x6241098, 0x6646710, 0x67134C0};
		case V300: case V310: case V320: case V321:
			return {0x276DC58, 0x6466474, 0x6241098, 0x6646710, 0x67AB4C0};
		case V400:
			return {0x27EDCB8, 0x6506474, 0x6241098, 0x6646710, 0x66E74C0};
		case V402: case V403: case V450: case V451:
			return {0x27EDCB8, 0x6505474, 0x6241098, 0x6646710, 0x66E74C0};
		case V500: case V502: case V510: case V550:
			return {0x291DD00, 0x66466EC, 0x6241098, 0x6646710, 0x6853510};
		case V600: case V602: case V650:
			return {0x2869D20, 0x65968EC, 0x65968EC + 0x24, 0x65968EC + 0x8C, 0x679F510};
		case V700: case V701: case V720: case V740: case V760: case V761:
			return {0x2859D50, 0x0AC8064, 0x0AC8064 + 0x24, 0x0AC8064 + 0x8C, 0x30C7510};
		case V800: case V820: case V840: case V860:
			return {0x2875D50, 0x0AC3064, 0x0AC3064 + 0x24, 0x0AC3064 + 0x8C, 0x30FB510};
		case V900:
			return {0x2755D50, 0x0D72064, 0x0D72064 + 0x24, 0x0D72064 + 0x8C, 0x2FDB510};
		case V905: case V920: case V940: case V960:
			return {0x2755D50, 0x0D73064, 0x0D73064 + 0x24, 0x0D73064 + 0x8C, 0x2FDB510};
		case V1000: case V1001: case V1020: case V1040: case V1060:
			return {0x2765D70, 0x0D79064, 0x0D79064 + 0x24, 0x0D79064 + 0x8C, 0x2FA3510};
		case V1100: case V1120: case V1140: case V1160:
			return {0x2875D70, INVALID_OFFSET, INVALID_OFFSET, INVALID_OFFSET, INVALID_OFFSET};
		case V1200: case V1202: case V1220: case V1240: case V1260:
		case V1270:
			return {0x2885E00, INVALID_OFFSET, INVALID_OFFSET, INVALID_OFFSET, INVALID_OFFSET};
		case V1300: case V1320:
			return {0x28C5E00, INVALID_OFFSET, INVALID_OFFSET, INVALID_OFFSET, INVALID_OFFSET};
		case V1340: case V1342: case V1360:
			return {0x28C9E80, INVALID_OFFSET, INVALID_OFFSET, INVALID_OFFSET, INVALID_OFFSET};
		case V1400: case V1410: case V1420: case V1422: case V1423:
		case V1440: case V1442:
			return {0x28D9EA0, INVALID_OFFSET, INVALID_OFFSET, INVALID_OFFSET, 0x315B510};
		default:
			return INVALID_FIRMWARE_INFO;
	}
}

}

uint32_t getSystemSwVersion() {
	static uint32_t version;
	if (version != 0) [[likely]] {
		return version;
	}
	size_t size = sizeof(version);
	sysctlbyname("kern.sdk_version", &version, &size, nullptr, 0);
	return version;
}

namespace offsets {

size_t allproc() {
	static size_t offset;
	if (offset != 0) [[likely]] {
		return offset;
	}
	offset = getFirmwareInfo(getSystemSwVersion()).allproc;
	return offset;
}

size_t security_flags() {
	return getFirmwareInfo(getSystemSwVersion()).securityFlags;
}

size_t qa_flags() {
	return getFirmwareInfo(getSystemSwVersion()).qaFlags;
}

size_t utoken_flags() {
	return getFirmwareInfo(getSystemSwVersion()).utokenFlags;
}

size_t root_vnode() {
	return getFirmwareInfo(getSystemSwVersion()).rootVnode;
}

}
