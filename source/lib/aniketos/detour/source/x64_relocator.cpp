/* Copyright (C) 2026 OnionHEN */

#include <aniketos/x64_relocator.h>

#include <aniketos/hde64.h>

#include <cstdint>
#include <cstring>
#include <limits>

namespace {

constexpr size_t kAbsoluteJumpSize = 14;
constexpr size_t kAbsoluteCallSize = 16;
constexpr size_t kConditionalJumpSize = 16;
constexpr size_t kMaxInstructions = 32;

enum class BranchKind : uint8_t {
  None,
  Call,
  Jump,
  ConditionalJump,
};

struct RelocatedInstruction {
  hde64s decoded{};
  size_t source_offset = 0;
  size_t destination_offset = 0;
  size_t destination_size = 0;
  BranchKind branch = BranchKind::None;
  uint8_t condition = 0;
};

struct RelocationContext {
  const uint8_t *source;
  uintptr_t source_address;
  size_t source_size;
  uint8_t *destination;
  uintptr_t destination_address;
  const RelocatedInstruction *instructions;
  size_t instruction_count;
  aniketos_x64_relocate_result *result;
};

void set_error(aniketos_x64_relocate_result *result,
               aniketos_x64_relocate_error error, size_t offset) {
  result->error = error;
  result->error_offset = offset;
}

size_t immediate_size(const hde64s &decoded) {
  size_t size = 0;
  if (decoded.flags & F_IMM8)
    size += 1;
  if (decoded.flags & F_IMM16)
    size += 2;
  if (decoded.flags & F_IMM32)
    size += 4;
  if (decoded.flags & F_IMM64)
    size += 8;
  return size;
}

bool is_rip_relative_memory(const hde64s &decoded) {
  return (decoded.flags & (F_MODRM | F_DISP32)) ==
             (F_MODRM | F_DISP32) &&
         decoded.modrm_mod == 0 && decoded.modrm_rm == 5;
}

bool add_signed_displacement(uintptr_t base, int32_t displacement,
                             uintptr_t *target) {
  if (displacement >= 0) {
    const uintptr_t amount = static_cast<uintptr_t>(displacement);
    if (base > std::numeric_limits<uintptr_t>::max() - amount)
      return false;
    *target = base + amount;
    return true;
  }

  const uintptr_t amount =
      static_cast<uintptr_t>(-static_cast<int64_t>(displacement));
  if (base < amount)
    return false;
  *target = base - amount;
  return true;
}

bool compute_relative_target(const RelocatedInstruction &instruction,
                             uintptr_t source_address, uintptr_t *target) {
  const hde64s &decoded = instruction.decoded;
  const int32_t displacement =
      (decoded.flags & F_IMM8)
          ? static_cast<int8_t>(decoded.imm.imm8)
          : static_cast<int32_t>(decoded.imm.imm32);
  const uintptr_t next =
      source_address + instruction.source_offset + decoded.len;
  return add_signed_displacement(next, displacement, target);
}

bool classify_relative(RelocatedInstruction &instruction) {
  const hde64s &decoded = instruction.decoded;
  if (!(decoded.flags & F_RELATIVE))
    return true;

  if (decoded.opcode == 0xe8 && (decoded.flags & F_IMM32)) {
    instruction.branch = BranchKind::Call;
    instruction.destination_size = kAbsoluteCallSize;
    return true;
  }
  if ((decoded.opcode == 0xe9 && (decoded.flags & F_IMM32)) ||
      (decoded.opcode == 0xeb && (decoded.flags & F_IMM8))) {
    instruction.branch = BranchKind::Jump;
    instruction.destination_size = kAbsoluteJumpSize;
    return true;
  }
  if (decoded.opcode >= 0x70 && decoded.opcode <= 0x7f &&
      (decoded.flags & F_IMM8)) {
    instruction.branch = BranchKind::ConditionalJump;
    instruction.condition = decoded.opcode & 0x0f;
    instruction.destination_size = kConditionalJumpSize;
    return true;
  }
  if (decoded.opcode == 0x0f && decoded.opcode2 >= 0x80 &&
      decoded.opcode2 <= 0x8f && (decoded.flags & F_IMM32)) {
    instruction.branch = BranchKind::ConditionalJump;
    instruction.condition = decoded.opcode2 & 0x0f;
    instruction.destination_size = kConditionalJumpSize;
    return true;
  }
  return false;
}

void write_absolute_jump(uint8_t *destination, uintptr_t target) {
  static constexpr uint8_t kPrefix[] = {0xff, 0x25, 0x00,
                                        0x00, 0x00, 0x00};
  std::memcpy(destination, kPrefix, sizeof(kPrefix));
  const uint64_t address = static_cast<uint64_t>(target);
  std::memcpy(destination + sizeof(kPrefix), &address, sizeof(address));
}

void write_absolute_call(uint8_t *destination, uintptr_t target) {
  static constexpr uint8_t kPrefix[] = {0xff, 0x15, 0x02, 0x00,
                                        0x00, 0x00, 0xeb, 0x08};
  std::memcpy(destination, kPrefix, sizeof(kPrefix));
  const uint64_t address = static_cast<uint64_t>(target);
  std::memcpy(destination + sizeof(kPrefix), &address, sizeof(address));
}

bool resolve_internal_target(const RelocationContext &context,
                             uintptr_t target, uintptr_t *mapped) {
  if (target < context.source_address) {
    *mapped = target;
    return true;
  }
  const size_t target_offset =
      static_cast<size_t>(target - context.source_address);
  if (target_offset >= context.source_size) {
    *mapped = target;
    return true;
  }

  for (size_t i = 0; i < context.instruction_count; ++i) {
    const RelocatedInstruction &instruction = context.instructions[i];
    if (instruction.source_offset == target_offset) {
      *mapped = context.destination_address + instruction.destination_offset;
      return true;
    }
  }
  return false;
}

bool relocate_rip_relative_memory(const RelocationContext &context,
                                  const RelocatedInstruction &instruction) {
  const hde64s &decoded = instruction.decoded;
  const size_t immediate = immediate_size(decoded);
  if (decoded.len < immediate + sizeof(int32_t)) {
    set_error(context.result, ANIKETOS_X64_RELOCATE_DECODE_ERROR,
              instruction.source_offset);
    return false;
  }
  const size_t displacement_offset =
      decoded.len - immediate - sizeof(int32_t);

  int32_t old_displacement = 0;
  std::memcpy(&old_displacement,
              context.source + instruction.source_offset +
                  displacement_offset,
              sizeof(old_displacement));
  const uintptr_t source_next =
      context.source_address + instruction.source_offset + decoded.len;
  uintptr_t target = 0;
  if (!add_signed_displacement(source_next, old_displacement, &target)) {
    set_error(context.result, ANIKETOS_X64_RELOCATE_DECODE_ERROR,
              instruction.source_offset);
    return false;
  }
  if (!resolve_internal_target(context, target, &target)) {
    set_error(context.result,
              ANIKETOS_X64_RELOCATE_INTERNAL_TARGET_NOT_BOUNDARY,
              instruction.source_offset);
    return false;
  }

  const uintptr_t destination_next = context.destination_address +
                                     instruction.destination_offset +
                                     decoded.len;
  const int64_t new_displacement =
      static_cast<int64_t>(target) - static_cast<int64_t>(destination_next);
  if (new_displacement < std::numeric_limits<int32_t>::min() ||
      new_displacement > std::numeric_limits<int32_t>::max()) {
    set_error(context.result,
              ANIKETOS_X64_RELOCATE_RIP_DISPLACEMENT_OUT_OF_RANGE,
              instruction.source_offset);
    return false;
  }
  const int32_t encoded = static_cast<int32_t>(new_displacement);
  std::memcpy(context.destination + instruction.destination_offset +
                  displacement_offset,
              &encoded, sizeof(encoded));
  return true;
}

}

extern "C" bool aniketos_x64_relocate(
    const uint8_t *source, uintptr_t source_address, uint8_t *destination,
    uintptr_t destination_address, size_t min_source_size,
    size_t destination_capacity, aniketos_x64_relocate_result *result) {
  if (!result)
    return false;
  *result = {};
  if (!source || !destination || source_address == 0 ||
      destination_address == 0 || min_source_size == 0) {
    set_error(result, ANIKETOS_X64_RELOCATE_INVALID_ARGUMENT, 0);
    return false;
  }

  RelocatedInstruction instructions[kMaxInstructions]{};
  size_t instruction_count = 0;
  size_t source_size = 0;
  size_t destination_size = 0;

  while (source_size < min_source_size) {
    if (instruction_count >= kMaxInstructions) {
      set_error(result, ANIKETOS_X64_RELOCATE_TOO_MANY_INSTRUCTIONS,
                source_size);
      return false;
    }
    RelocatedInstruction &instruction = instructions[instruction_count];
    instruction.source_offset = source_size;
    instruction.destination_offset = destination_size;
    const unsigned decoded_size =
        hde64_disasm(source + source_size, &instruction.decoded);
    if (decoded_size == 0 || (instruction.decoded.flags & F_ERROR)) {
      set_error(result, ANIKETOS_X64_RELOCATE_DECODE_ERROR, source_size);
      return false;
    }
    instruction.destination_size = instruction.decoded.len;
    if (!classify_relative(instruction)) {
      set_error(result, ANIKETOS_X64_RELOCATE_UNSUPPORTED_RELATIVE,
                source_size);
      return false;
    }
    if (is_rip_relative_memory(instruction.decoded) &&
        instruction.decoded.p_67 != 0) {
      set_error(result, ANIKETOS_X64_RELOCATE_UNSUPPORTED_RELATIVE,
                source_size);
      return false;
    }
    source_size += instruction.decoded.len;
    destination_size += instruction.destination_size;
    ++instruction_count;
  }

  result->source_size = source_size;
  if (destination_size > destination_capacity ||
      kAbsoluteJumpSize > destination_capacity - destination_size) {
    set_error(result, ANIKETOS_X64_RELOCATE_OUTPUT_TOO_SMALL, source_size);
    return false;
  }

  const RelocationContext context{
      source, source_address, source_size, destination,
      destination_address, instructions, instruction_count, result};

  for (size_t i = 0; i < instruction_count; ++i) {
    const RelocatedInstruction &instruction = instructions[i];
    uint8_t *output = destination + instruction.destination_offset;
    if (instruction.branch == BranchKind::None) {
      std::memcpy(output, source + instruction.source_offset,
                  instruction.decoded.len);
      if (is_rip_relative_memory(instruction.decoded) &&
          !relocate_rip_relative_memory(context, instruction))
        return false;
      continue;
    }

    uintptr_t target = 0;
    if (!compute_relative_target(instruction, source_address, &target)) {
      set_error(result, ANIKETOS_X64_RELOCATE_UNSUPPORTED_RELATIVE,
                instruction.source_offset);
      return false;
    }
    if (!resolve_internal_target(context, target, &target)) {
      set_error(result, ANIKETOS_X64_RELOCATE_INTERNAL_TARGET_NOT_BOUNDARY,
                instruction.source_offset);
      return false;
    }

    if (instruction.branch == BranchKind::Call) {
      write_absolute_call(output, target);
    } else if (instruction.branch == BranchKind::Jump) {
      write_absolute_jump(output, target);
    } else {
      output[0] = static_cast<uint8_t>(0x70 | (instruction.condition ^ 1u));
      output[1] = static_cast<uint8_t>(kAbsoluteJumpSize);
      write_absolute_jump(output + 2, target);
    }
  }

  write_absolute_jump(destination + destination_size,
                      source_address + source_size);
  result->trampoline_size = destination_size + kAbsoluteJumpSize;
  result->error = ANIKETOS_X64_RELOCATE_OK;
  result->error_offset = 0;
  return true;
}

extern "C" const char *aniketos_x64_relocate_error_string(
    aniketos_x64_relocate_error error) {
  switch (error) {
  case ANIKETOS_X64_RELOCATE_OK:
    return "ok";
  case ANIKETOS_X64_RELOCATE_INVALID_ARGUMENT:
    return "invalid argument";
  case ANIKETOS_X64_RELOCATE_DECODE_ERROR:
    return "instruction decode error";
  case ANIKETOS_X64_RELOCATE_TOO_MANY_INSTRUCTIONS:
    return "too many instructions";
  case ANIKETOS_X64_RELOCATE_OUTPUT_TOO_SMALL:
    return "trampoline output too small";
  case ANIKETOS_X64_RELOCATE_UNSUPPORTED_RELATIVE:
    return "unsupported relative instruction";
  case ANIKETOS_X64_RELOCATE_INTERNAL_TARGET_NOT_BOUNDARY:
    return "internal target is not an instruction boundary";
  case ANIKETOS_X64_RELOCATE_RIP_DISPLACEMENT_OUT_OF_RANGE:
    return "RIP-relative displacement is out of range";
  }
  return "unknown relocation error";
}
