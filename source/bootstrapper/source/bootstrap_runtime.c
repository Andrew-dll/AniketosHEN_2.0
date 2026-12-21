/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "bootstrap_runtime.h"

#include "bootstrap_notify.h"
#include "elfldr.h"
#include "faulthandler.h"

#include <setjmp.h>
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>

jmp_buf g_catch_buf;

void bootstrap_runtime_cleanup(void) {
  bootstrap_notify("notify.boot.cleaned_up");
  exit(0);
}

bool bootstrap_runtime_prepare(void) {
  signal(SIGCHLD, SIG_IGN);
  fault_handler_init(bootstrap_runtime_cleanup);

  if (elfldr_raise_privileges(getpid()) != 0) {
    bootstrap_notify("notify.priv.unable");
    return false;
  }
  return true;
}
