#pragma once

#include <stddef.h>
#include <stdint.h>

static constexpr size_t NID_LENGTH = 11;

union Nid {
	char str[NID_LENGTH + 1];
	struct __attribute__((packed)) data_t {
		int_fast64_t low;
		int_fast32_t hi;
	} data;

	Nid() noexcept = default;

	explicit constexpr Nid(const char *nid) noexcept : str{} {
		__builtin_memcpy(str, nid, NID_LENGTH);
		str[NID_LENGTH] = '\0';
	}

	constexpr int_fast64_t operator<=>(const Nid &rhs) const {
		const data_t lhs = asData();
		const data_t right = rhs.asData();
		if (lhs.low != right.low) {
			return lhs.low < right.low ? -1 : 1;
		}
		if (lhs.hi != right.hi) {
			return lhs.hi < right.hi ? -1 : 1;
		}
		return 0;
	}

	constexpr bool operator==(const Nid &rhs) const {
		const data_t lhs = asData();
		const data_t right = rhs.asData();
		return lhs.low == right.low && lhs.hi == right.hi;
	}

	private:
		constexpr data_t asData() const {
			return __builtin_bit_cast(data_t, str);
		}
};

namespace nid {

static constexpr Nid _errno{"9BcDykPmo1I"};
static constexpr Nid _nanosleep{"NhpspxdjEKU"};
static constexpr Nid get_authinfo{"igMefp4SAv0"};
static constexpr Nid pipe{"-Jp7F+pXxNg"};
static constexpr Nid sceKernelDlsym{"LwG8g3niqwA"};
static constexpr Nid sceSysmoduleLoadModule{"g8cM39EUZ6o"};
static constexpr Nid sceSysmoduleLoadModuleByNameInternal{"CU8m+Qs+HN4"};
static constexpr Nid sceSysmoduleLoadModuleInternal{"39iV5E1HoCk"};
static constexpr Nid sceSystemServiceAddLocalProcess{"0cl8SuwosPQ"};
static constexpr Nid sceSystemServiceGetAppStatus{"t5ShV0jWEFE"};
static constexpr Nid setsockopt{"fFxGkxF2bVo"};
static constexpr Nid socket{"TU-d9PfIHPM"};
static constexpr Nid socketpair{"MZb0GKT3mo8"};
static constexpr Nid usleep{"QcteRwbsnV0"};

}
