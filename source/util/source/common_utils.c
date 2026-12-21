/* Copyright (C) 2025 OnionHEN / LightningMods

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
<http://www.gnu.org/licenses/>.  */

#include "common_utils.h"

#include <stdio.h>

#include <aniketos/net.h>
#include <aniketos/payload.h>
#include <aniketos/platform.h>

int launchApp(const char *titleId);

int get_ip_address(char *ip_address, size_t size)
{
    const aniketos_net_ip_status status =
        aniketos_net_get_ip_address(ip_address, size);
    return status == ANIKETOS_NET_IP_OK ? 0 : -1;
}

bool copyFile(const char *source, const char *destination)
{
    if (source == NULL || source[0] == '\0' || destination == NULL ||
        destination[0] == '\0')
    {
        return false;
    }

    FILE *src = fopen(source, "rb");
    if (src == NULL)
    {
        aniketos_notify(false, "notify.fs.copy_file", source);
        return false;
    }

    FILE *dest = fopen(destination, "wb");
    if (dest == NULL)
    {
        aniketos_notify(false, "notify.fs.copy_file", destination);
        fclose(src);
        return false;
    }

    char buffer[4096];
    const char *failed_path = NULL;
    size_t bytes = 0;
    while ((bytes = fread(buffer, 1, sizeof(buffer), src)) > 0)
    {
        if (fwrite(buffer, 1, bytes, dest) != bytes)
        {
            failed_path = destination;
            break;
        }
    }
    if (failed_path == NULL && ferror(src))
    {
        failed_path = source;
    }
    if (fclose(dest) != 0 && failed_path == NULL)
    {
        failed_path = destination;
    }
    if (fclose(src) != 0 && failed_path == NULL)
    {
        failed_path = source;
    }
    if (failed_path != NULL)
    {
        remove(destination);
        aniketos_notify(false, "notify.fs.copy_file", failed_path);
        return false;
    }
    return true;
}

bool load_payload(const char *path)
{
    return aniketos_payload_load(path, NULL);
}

bool load_payload_with_key(const char *path, const char *key)
{
    return aniketos_payload_load_with_key(path, NULL, key);
}

int launchApp(const char *titleId)
{
    if (titleId == NULL || titleId[0] == '\0')
    {
        return -1;
    }

    int id = 0;
    const int res = sceUserServiceGetForegroundUser(&id);
    if (res != 0)
    {
        return res;
    }
    if (id < 0)
    {
        return -1;
    }

    LncAppParam param = {sizeof(LncAppParam), id, 0, 0, Flag_None};

    const int err = sceLncUtilLaunchApp(titleId, NULL, &param);
    if (err >= 0)
    {
        return err;
    }
    if ((uint32_t)err == SCE_LNC_ERROR_APP_NOT_FOUND)
    {
        aniketos_notify(true, "notify.app.not_found", titleId);
    }
    return err;
}
