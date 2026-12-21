void toolbox_wait_started(pid_t pid) {
  for (const char *sprx_name : kShellUiReadySprx) {
    if (toolbox_sprx_loaded(pid, sprx_name))
      continue;
    const uint32_t generation = g_rest_gen.load(std::memory_order_acquire);
    if (toolbox_wait_shellui_sprx(pid, generation))
      toolbox_wait_resume_delay(pid, generation);
    return;
  }
}
