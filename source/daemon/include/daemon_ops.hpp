/* Copyright (C) 2025 OnionHEN / LightningMods */
#pragma once

#include <atomic>
#include <cstdint>
#include <pthread.h>
#include <string>
#include <sys/types.h>

#include <aniketos/ipc_server.hpp>
#include <msg.hpp>

using clientArgs = aniketos::IpcClientArgs;

extern bool is_handler_enabled;
extern std::atomic_bool g_stack_shutting_down;

bool LoadSettings(bool force = false);
void SettingsNoteDiskWritten();

void reply(int sender_socket, bool error, std::string out_var = "Nothing");
int daemon_last_ipc_error();
bool remount(const char *dev, const char *path, int mnt_flag);
int change_permissions_recursive(const char *path);
bool test_sb_file(const char *filename);
int get_shellui_pid();
int get_game_pid();
void ForceKillProc(int pid);
void cmd_restart_shellui(void);
bool set_fan_threshold(int temp);
bool restore_automatic_fan();
void *fan_maintenance_thread(void *args) noexcept;
void *fps_sampler_thread(void *args) noexcept;
void *vsync_fps_sampler_thread(void *args) noexcept;
void *system_language_poll_thread(void *args) noexcept;

[[noreturn]] void cmd_shutdown_aniketos_stack(void);

bool cmd_enable_toolbox();
void toolbox_on_new_shellui(pid_t pid);
void toolbox_on_resume();

void *IPC_loop(void *args);
void *control_tcp_loop(void *args);
void control_tcp_restart();
bool control_tcp_is_listening();
void restart_crit_ipc_server();
bool crit_ipc_is_listening();
void handleIPC(clientArgs *client, std::string &inputStr,
               DaemonCommands command);

bool GetFileContents(const char *path, char **buffer);
bool Get_Running_App_TID(std::string &title_id, int &BigAppid);
bool Open_Utility_Elf(const char *path, uint8_t **buffer);

void app_jailbreak_set_enabled(bool enabled);
bool app_jailbreak_elevate_pid(pid_t pid);
bool app_jailbreak_on_big_app_started(pid_t pid, uint32_t app_id,
                                      const char *title_id);
bool app_jailbreak_on_big_app_exited(pid_t pid, uint32_t app_id,
                                     const char *title_id);
bool app_jailbreak_runtime_start(pthread_t *thread);
void *app_lifecycle_listener_thread(void *args) noexcept;
void *fifo_and_dumper_thread(void *args) noexcept;
void app_lifecycle_listener_stop();
void *runtime_supervisor_thread(void *args) noexcept;
pid_t runtime_owned_util_pid();
pid_t runtime_owned_private_loader_pid();
void *resume_recovery_thread(void *args) noexcept;
