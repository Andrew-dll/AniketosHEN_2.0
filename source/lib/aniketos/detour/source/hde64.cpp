/*
 * Hacker Disassembler Engine 64 C
 * Copyright (c) 2008-2009, Vyacheslav Patkov.
 * All rights reserved.
 *
 */

#if defined(_M_X64) || defined(__x86_64__) || defined(ANIKETOS_HOST_TEST)

#include <aniketos/hde64.h>
#include <aniketos/table64.h>

#include <cstring>

namespace {

constexpr uint8_t kMaxInstructionLength = 15;
constexpr uint8_t kPrefixScanLimit = 16;

template <typename T>
T read_value(const uint8_t *data) {
  T value;
  std::memcpy(&value, data, sizeof(value));
  return value;
}

bool apply_prefix(uint8_t prefix, hde64s *hs, uint8_t &prefixes) {
  switch (prefix) {
    case 0xf3:
      hs->p_rep = prefix;
      prefixes |= PRE_F3;
      return true;
    case 0xf2:
      hs->p_rep = prefix;
      prefixes |= PRE_F2;
      return true;
    case 0xf0:
      hs->p_lock = prefix;
      prefixes |= PRE_LOCK;
      return true;
    case 0x26:
    case 0x2e:
    case 0x36:
    case 0x3e:
    case 0x64:
    case 0x65:
      hs->p_seg = prefix;
      prefixes |= PRE_SEG;
      return true;
    case 0x66:
      hs->p_66 = prefix;
      prefixes |= PRE_66;
      return true;
    case 0x67:
      hs->p_67 = prefix;
      prefixes |= PRE_67;
      return true;
    default:
      return false;
  }
}

}

unsigned int hde64_disasm(const void *code, hde64s *hs) {
  std::memset(hs, 0, sizeof(hde64s));

  const uint8_t *const start = static_cast<const uint8_t *>(code);
  const uint8_t *cursor = start;
  const uint8_t *table = hde64_table;

  uint8_t prefixes = 0;
  uint8_t byte = 0;
  for (uint8_t remaining = kPrefixScanLimit; remaining != 0; --remaining) {
    byte = *cursor++;
    if (!apply_prefix(byte, hs, prefixes))
      break;
  }

  hs->flags = static_cast<uint32_t>(prefixes) << 23;

  if (prefixes == 0)
    prefixes |= PRE_NONE;

  bool opcode_error = false;
  bool has_0f_map = false;
  bool has_imm64 = false;
  uint8_t opcode = 0;
  uint8_t opcode_flags = 0;

  if ((byte & 0xf0) == 0x40) {
    hs->flags |= F_PREFIX_REX;
    hs->rex = byte;
    hs->rex_w = (byte & 0xf) >> 3;
    if (hs->rex_w && (*cursor & 0xf8) == 0xb8)
      has_imm64 = true;
    hs->rex_r = (byte & 7) >> 2;
    hs->rex_x = (byte & 3) >> 1;
    hs->rex_b = byte & 1;
    byte = *cursor++;
    if ((byte & 0xf0) == 0x40) {
      opcode = byte;
      opcode_error = true;
    }
  }

  if (!opcode_error) {
    hs->opcode = byte;
    if (byte == 0x0f) {
      hs->opcode2 = byte = *cursor++;
      has_0f_map = true;
      table += DELTA_OPCODES;
    } else if (byte >= 0xa0 && byte <= 0xa3) {
      has_imm64 = true;
      if (prefixes & PRE_67)
        prefixes |= PRE_66;
      else
        prefixes &= ~PRE_66;
    }

    opcode = byte;
    opcode_flags = table[table[opcode / 4] + (opcode % 4)];
    if (opcode_flags == C_ERROR)
      opcode_error = true;
  }

  if (opcode_error) {
    hs->flags |= F_ERROR | F_ERROR_OPCODE;
    opcode_flags = 0;
    if ((opcode & 0xfd) == 0x24)
      ++opcode_flags;
  }

  uint8_t group_reg_mask = 0;
  if (opcode_flags & C_GROUP) {
    const uint16_t group = read_value<uint16_t>(table + (opcode_flags & 0x7f));
    opcode_flags = static_cast<uint8_t>(group);
    group_reg_mask = static_cast<uint8_t>(group >> 8);
  }

  if (has_0f_map) {
    const uint8_t *const prefix_table = hde64_table + DELTA_PREFIXES;
    if (prefix_table[prefix_table[opcode / 4] + (opcode % 4)] & prefixes)
      hs->flags |= F_ERROR | F_ERROR_OPCODE;
  }

  if (opcode_flags & C_MODRM) {
    hs->flags |= F_MODRM;
    byte = *cursor++;
    hs->modrm = byte;
    uint8_t mod = byte >> 6;
    const uint8_t rm = byte & 7;
    const uint8_t reg = (byte & 0x3f) >> 3;
    hs->modrm_mod = mod;
    hs->modrm_rm = rm;
    hs->modrm_reg = reg;

    if (group_reg_mask && ((group_reg_mask << reg) & 0x80))
      hs->flags |= F_ERROR | F_ERROR_OPCODE;

    if (!has_0f_map && opcode >= 0xd9 && opcode <= 0xdf) {
      uint8_t fpu_entry = opcode - 0xd9;
      if (mod == 3) {
        const uint8_t *const fpu_table =
            hde64_table + DELTA_FPU_MODRM + fpu_entry * 8;
        fpu_entry = fpu_table[reg] << rm;
      } else {
        const uint8_t *const fpu_table = hde64_table + DELTA_FPU_REG;
        fpu_entry = fpu_table[fpu_entry] << reg;
      }
      if (fpu_entry & 0x80)
        hs->flags |= F_ERROR | F_ERROR_OPCODE;
    }

    if (prefixes & PRE_LOCK) {
      if (mod == 3) {
        hs->flags |= F_ERROR | F_ERROR_LOCK;
      } else {
        const uint8_t *lock_table = nullptr;
        const uint8_t *lock_table_end = nullptr;
        uint8_t lock_opcode = opcode;
        if (has_0f_map) {
          lock_table = hde64_table + DELTA_OP2_LOCK_OK;
          lock_table_end = lock_table + DELTA_OP_ONLY_MEM - DELTA_OP2_LOCK_OK;
        } else {
          lock_table = hde64_table + DELTA_OP_LOCK_OK;
          lock_table_end = lock_table + DELTA_OP2_LOCK_OK - DELTA_OP_LOCK_OK;
          lock_opcode &= 0xfe;
        }
        bool lock_allowed = false;
        for (; lock_table != lock_table_end; lock_table += 2) {
          if (lock_table[0] == lock_opcode) {
            if (!((lock_table[1] << reg) & 0x80))
              lock_allowed = true;
            break;
          }
        }
        if (!lock_allowed)
          hs->flags |= F_ERROR | F_ERROR_LOCK;
      }
    }

    bool skip_operand_rules = false;
    bool operand_error = false;
    if (has_0f_map) {
      switch (opcode) {
        case 0x20:
        case 0x22:
          mod = 3;
          skip_operand_rules = true;
          operand_error = reg > 4 || reg == 1;
          break;
        case 0x21:
        case 0x23:
          mod = 3;
          skip_operand_rules = true;
          operand_error = reg == 4 || reg == 5;
          break;
      }
    } else {
      switch (opcode) {
        case 0x8c:
          skip_operand_rules = true;
          operand_error = reg > 5;
          break;
        case 0x8e:
          skip_operand_rules = true;
          operand_error = reg == 1 || reg > 5;
          break;
      }
    }

    if (!skip_operand_rules) {
      if (mod == 3) {
        const uint8_t *entry = hde64_table +
            (has_0f_map ? DELTA_OP2_ONLY_MEM : DELTA_OP_ONLY_MEM);
        const uint8_t *const entry_end = has_0f_map
            ? hde64_table + sizeof(hde64_table)
            : hde64_table + DELTA_OP2_ONLY_MEM;
        while (entry != entry_end) {
          const uint8_t candidate = entry[0];
          const uint8_t prefix_mask = entry[1];
          const uint8_t reg_mask = entry[2];
          entry += 3;
          if (candidate == opcode) {
            if ((prefix_mask & prefixes) && !((reg_mask << reg) & 0x80))
              operand_error = true;
            break;
          }
        }
      } else if (has_0f_map) {
        switch (opcode) {
          case 0x50:
          case 0xd7:
          case 0xf7:
            if (prefixes & (PRE_NONE | PRE_66))
              operand_error = true;
            break;
          case 0xd6:
            if (prefixes & (PRE_F2 | PRE_F3))
              operand_error = true;
            break;
          case 0xc5:
            operand_error = true;
            break;
        }
      }
    }

    if (operand_error)
      hs->flags |= F_ERROR | F_ERROR_OPERAND;

    if (reg <= 1) {
      if (opcode == 0xf6)
        opcode_flags |= C_IMM8;
      else if (opcode == 0xf7)
        opcode_flags |= C_IMM_P66;
    }

    uint8_t displacement_size = 0;
    switch (mod) {
      case 0:
        if (prefixes & PRE_67) {
          if (rm == 6)
            displacement_size = 2;
        } else if (rm == 5) {
          displacement_size = 4;
        }
        break;
      case 1:
        displacement_size = 1;
        break;
      case 2:
        displacement_size = 2;
        if (!(prefixes & PRE_67))
          displacement_size <<= 1;
        break;
    }

    if (mod != 3 && rm == 4) {
      hs->flags |= F_SIB;
      byte = *cursor++;
      hs->sib = byte;
      hs->sib_scale = byte >> 6;
      hs->sib_index = (byte & 0x3f) >> 3;
      hs->sib_base = byte & 7;
      if (hs->sib_base == 5 && (mod & 1) == 0)
        displacement_size = 4;
    }

    if (displacement_size == 1) {
      hs->flags |= F_DISP8;
      hs->disp.disp8 = *cursor;
    } else if (displacement_size == 2) {
      hs->flags |= F_DISP16;
      hs->disp.disp16 = read_value<uint16_t>(cursor);
    } else if (displacement_size == 4) {
      hs->flags |= F_DISP32;
      hs->disp.disp32 = read_value<uint32_t>(cursor);
    }
    cursor += displacement_size;
  } else if (prefixes & PRE_LOCK) {
    hs->flags |= F_ERROR | F_ERROR_LOCK;
  }

  bool finish_early = false;
  bool goto_rel32 = false;
  bool use_imm16 = false;

  if (opcode_flags & C_IMM_P66) {
    if (opcode_flags & C_REL32) {
      if (prefixes & PRE_66) {
        hs->flags |= F_IMM16 | F_RELATIVE;
        hs->imm.imm16 = read_value<uint16_t>(cursor);
        cursor += 2;
        finish_early = true;
      } else {
        goto_rel32 = true;
      }
    } else if (has_imm64) {
      hs->flags |= F_IMM64;
      hs->imm.imm64 = read_value<uint64_t>(cursor);
      cursor += 8;
    } else if (!(prefixes & PRE_66)) {
      hs->flags |= F_IMM32;
      hs->imm.imm32 = read_value<uint32_t>(cursor);
      cursor += 4;
    } else {
      use_imm16 = true;
    }
  }

  if (!finish_early) {
    if (!goto_rel32) {
      if ((opcode_flags & C_IMM16) || use_imm16) {
        hs->flags |= F_IMM16;
        hs->imm.imm16 = read_value<uint16_t>(cursor);
        cursor += 2;
      }
      if (opcode_flags & C_IMM8) {
        hs->flags |= F_IMM8;
        hs->imm.imm8 = *cursor++;
      }
    }
    if (goto_rel32 || (opcode_flags & C_REL32)) {
      hs->flags |= F_IMM32 | F_RELATIVE;
      hs->imm.imm32 = read_value<uint32_t>(cursor);
      cursor += 4;
    } else if (opcode_flags & C_REL8) {
      hs->flags |= F_IMM8 | F_RELATIVE;
      hs->imm.imm8 = *cursor++;
    }
  }

  hs->len = static_cast<uint8_t>(cursor - start);
  if (hs->len > kMaxInstructionLength) {
    hs->flags |= F_ERROR | F_ERROR_LENGTH;
    hs->len = kMaxInstructionLength;
  }
  return static_cast<unsigned int>(hs->len);
}

#endif
