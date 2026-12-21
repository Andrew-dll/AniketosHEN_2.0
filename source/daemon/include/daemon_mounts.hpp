/*
Copyright (C) 2026 ItsJokerZz

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.
*/

#pragma once

#include <string>

inline constexpr const char *external_mount_sources[] = {
    "/mnt/usb0", "/mnt/usb1", "/mnt/usb2", "/mnt/usb3", "/mnt/usb4",
    "/mnt/usb5", "/mnt/usb6", "/mnt/usb7", "/mnt/ext0", "/mnt/ext1",
};

int unmount_drives();
int unmount_sandboxes();

std::string mount_drives_for_app(const std::string &title_id);
std::string mount_drives_now(const std::string &title_id);
int mount_data_everywhere();
bool mount_data_now(const std::string &title_id);

int unmount_drives_in(const std::string &sandbox);

int reap_sandboxes(const std::string &keep = "");

bool set_mount_external(bool wanted, std::string &message);
void *mounts_maintenance_thread(void *args);
