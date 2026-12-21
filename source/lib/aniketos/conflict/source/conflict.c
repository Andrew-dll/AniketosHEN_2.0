/* Copyright (C) 2026 OnionHEN / LightningMods */

#include <aniketos/conflict.h>
#include <aniketos/elf_name.h>
#include <aniketos/proc_query.h>

#include <stddef.h>
#include <string.h>

static const char *const kEtaHenNames[] = {
    "etaHEN Utility Daemon",
    "etaHEN Critical services",
    NULL,
};

static const char *const kYoncoreNames[] = {
    "Yoncore.elf",
    NULL,
};

static const char *const kKylinCoreNames[] = {
    "kylin-core.elf",
    NULL,
};

static const char *const kWmdwJwmNames[] = {
    "wmdw-jwm.elf",
    NULL,
};

static const char *const kCheatRunnerNames[] = {
    "CheatRunner.elf",
    NULL,
};

static const AniketosConflictStrategy kStrategies[] = {
    {"etaHEN", kEtaHenNames},
    {"Yoncore", kYoncoreNames},
    {"kylin-core", kKylinCoreNames},
    {"wmdw-jwm", kWmdwJwmNames},
    {"CheatRunner", kCheatRunnerNames},
};

const AniketosConflictStrategy *aniketos_conflict_strategies(size_t *out_count) {
  if (out_count)
    *out_count = sizeof(kStrategies) / sizeof(kStrategies[0]);
  return kStrategies;
}

enum { kNameBufferSize = 64, kCandidateMax = 16 };

static const size_t kTruncationLengths[] = {
    (size_t)ANIKETOS_PROC_KI_COMM_LEN,
    (size_t)ANIKETOS_PROC_KI_TDNAM_LEN,
};

enum { kTruncationCount = sizeof(kTruncationLengths) / sizeof(kTruncationLengths[0]) };

static int add_unique_candidate(const char **candidates, size_t *count,
                                size_t capacity, const char *name) {
  if (!name || !name[0] || *count >= capacity)
    return 0;
  for (size_t i = 0; i < *count; ++i) {
    if (strcmp(candidates[i], name) == 0)
      return 0;
  }
  candidates[(*count)++] = name;
  return 1;
}

static int process_is_live(aniketos_conflict_find_pid_fn find_pid,
                           const char *name) {
  const size_t name_length = strlen(name);
  const size_t stem_length = aniketos_elf_name_stem_n(name, name_length);
  if (stem_length == 0 || stem_length >= (size_t)kNameBufferSize)
    return find_pid(name) > 0;

  char stem[kNameBufferSize];
  char with_elf[kNameBufferSize];
  char truncations[kCandidateMax][kNameBufferSize];
  memcpy(stem, name, stem_length);
  stem[stem_length] = '\0';

  int have_with_elf = 0;
  if (stem_length + (size_t)ANIKETOS_ELF_SUFFIX_LEN <
      (size_t)kNameBufferSize) {
    memcpy(with_elf, stem, stem_length);
    memcpy(with_elf + stem_length, ANIKETOS_ELF_SUFFIX,
           (size_t)ANIKETOS_ELF_SUFFIX_LEN + 1);
    have_with_elf = 1;
  }

  const char *candidates[kCandidateMax];
  size_t candidate_count = 0;
  add_unique_candidate(candidates, &candidate_count, kCandidateMax, name);
  add_unique_candidate(candidates, &candidate_count, kCandidateMax, stem);
  if (have_with_elf)
    add_unique_candidate(candidates, &candidate_count, kCandidateMax,
                         with_elf);

  const size_t base_count = candidate_count;
  size_t truncation_count = 0;
  for (size_t i = 0; i < base_count && truncation_count < kCandidateMax; ++i) {
    const size_t length = strlen(candidates[i]);
    for (size_t k = 0; k < kTruncationCount && truncation_count < kCandidateMax;
         ++k) {
      const size_t limit = kTruncationLengths[k];
      if (length <= limit)
        continue;
      memcpy(truncations[truncation_count], candidates[i], limit);
      truncations[truncation_count][limit] = '\0';
      add_unique_candidate(candidates, &candidate_count, kCandidateMax,
                           truncations[truncation_count]);
      ++truncation_count;
    }
  }

  for (size_t i = 0; i < candidate_count; ++i) {
    if (find_pid(candidates[i]) > 0)
      return 1;
  }
  return 0;
}

const char *aniketos_conflict_scan(const AniketosConflictStrategy *strategies,
                                  size_t count,
                                  aniketos_conflict_find_pid_fn find_pid) {
  if (!strategies || !find_pid || count == 0)
    return NULL;

  for (size_t i = 0; i < count; ++i) {
    const AniketosConflictStrategy *strategy = &strategies[i];
    if (!strategy->family || !strategy->family[0] || !strategy->proc_names)
      continue;
    for (const char *const *name = strategy->proc_names; *name; ++name) {
      if ((*name)[0] && process_is_live(find_pid, *name))
        return strategy->family;
    }
  }
  return NULL;
}

const char *aniketos_conflict_detect_with(aniketos_conflict_find_pid_fn find_pid) {
  size_t count = 0;
  const AniketosConflictStrategy *strategies = aniketos_conflict_strategies(&count);
  return aniketos_conflict_scan(strategies, count, find_pid);
}

const char *aniketos_conflict_detect(void) {
#if defined(ANIKETOS_HOST_TEST)
  return NULL;
#else
  return aniketos_conflict_detect_with(aniketos_find_pid);
#endif
}
