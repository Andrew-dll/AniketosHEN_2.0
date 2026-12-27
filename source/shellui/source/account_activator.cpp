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

#include "../headers/account_activator.h"
#include <aniketos/reg_entity.h>

#include <cctype>
#include <cstdio>
#include <cstring>

Activator::Activator(bool skip_userservice_init) : currentUser{} {
    currentUser.account_number = -1;
    currentUser.userId = -1;

    if (!skip_userservice_init &&
        sceUserServiceInitialize(nullptr) != 0)
        return;

    const auto terminate_userservice = [&]() {
        if (!skip_userservice_init)
            sceUserServiceTerminate();
    };

    int user_id = -1;
    char username[100] = {};
    if (sceUserServiceGetForegroundUser(&user_id) != 0) {
        terminate_userservice();
        return;
    }
    currentUser.userId = user_id;

    currentUser.account_number = GetRegistryFromUserId(user_id);
    if (currentUser.account_number == -1) {
        terminate_userservice();
        return;
    }

    if (!GetAccountID(currentUser.account_number, currentUser.accountID)) {
        currentUser.account_number = -1;
        terminate_userservice();
        return;
    }

    if (sceUserServiceGetUserName(user_id, username, sizeof(username)) == 0) {
        currentUser.Username = std::string(username);
    } else if (currentUser.accountID == 0) {
        currentUser.account_number = -1;
        terminate_userservice();
        return;
    }

    GetAccountType(currentUser.account_number, currentUser.AccountType);
    terminate_userservice();
}

int32_t Activator::GetRegistryFromUserId(int32_t user_id) {
    for (int32_t slot = 1; slot <= 16; ++slot) {
        int32_t registry_user_id = -1;
        const int entity = GetEntityNumber(slot, USER_ID_ENTITY_NUMBER,
                                           USER_ID_ENTITY_NUMBER_2);
        if (sceRegMgrGetInt_hook(entity, &registry_user_id) == 0 &&
            registry_user_id == user_id)
            return slot;
    }
    return -1;
}

bool Activator::GetAccountID(uint32_t account_number, uint64_t &account_id) {
    const int entity = GetEntityNumber(account_number, ACCOUNT_ID_ENTITY_NUMBER,
                                       ACCOUNT_ID_ENTITY_NUMBER_2);
    account_id = 0;
    return sceRegMgrGetBin(entity, &account_id, sizeof(account_id)) == 0;
}

bool Activator::SetAccountID(uint32_t account_number, uint64_t account_id) {
    const int entity = GetEntityNumber(account_number, ACCOUNT_ID_ENTITY_NUMBER,
                                       ACCOUNT_ID_ENTITY_NUMBER_2);
    return sceRegMgrSetBin(entity, &account_id, sizeof(account_id)) == 0;
}

bool Activator::SetAccountType(uint32_t account_number, char *account_type) {
    const int entity = GetEntityNumber(account_number,
                                       ACCOUNT_TYPE_ENTITY_NUMBER,
                                       ACCOUNT_TYPE_ENTITY_NUMBER_2);
    return sceRegMgrSetStr(entity, account_type, ACCOUNT_TYPE_MAX) == 0;
}

uint32_t Activator::GetAccountType(uint32_t account_number,
                                   char *account_type) {
    const int entity = GetEntityNumber(account_number,
                                       ACCOUNT_TYPE_ENTITY_NUMBER,
                                       ACCOUNT_TYPE_ENTITY_NUMBER_2);
    return sceRegMgrGetStr(entity, account_type, ACCOUNT_TYPE_MAX);
}

uint32_t Activator::GetAccountFlags(uint32_t account_number) {
    const int entity = GetEntityNumber(account_number,
                                       ACCOUNT_ENTITY_FLAGS_NUMBER,
                                       ACCOUNT_ENTITY_FLAGS_NUMBER_2);
    int value = 0;
    sceRegMgrGetInt_hook(entity, &value);
    return value;
}

bool Activator::SetAccountFlags(uint32_t account_number, uint32_t flags) {
    const int entity = GetEntityNumber(account_number,
                                       ACCOUNT_ENTITY_FLAGS_NUMBER,
                                       ACCOUNT_ENTITY_FLAGS_NUMBER_2);
    return sceRegMgrSetInt(entity, flags) == 0;
}

bool Activator::IsNotActivated() {
    return currentUser.accountID == 0;
}

bool Activator::Activate() {
    if (!Valid() || !IsNotActivated())
        return false;

    return WriteAccountID(GenerateAccountID(currentUser.Username.c_str()));
}

bool Activator::Activate(uint64_t requested_account_id) {
    if (!Valid() || requested_account_id == 0)
        return false;

    return WriteAccountID(requested_account_id);
}

bool Activator::WriteAccountID(uint64_t account_id) {
    if (!Valid() || account_id == 0)
        return false;

    char account_type[ACCOUNT_TYPE_MAX] = "np";
    constexpr uint32_t kAccountFlags = 4098;

    if (!SetAccountID(currentUser.account_number, account_id) ||
        !SetAccountType(currentUser.account_number, account_type) ||
        !SetAccountFlags(currentUser.account_number, kAccountFlags))
        return false;

    currentUser.accountID = account_id;
    memcpy(currentUser.AccountType, account_type, ACCOUNT_TYPE_MAX);
    return true;
}

uint64_t Activator::GenerateAccountID(const char *username) {
    uint64_t base = 0x5EAF00D / 0xCA7F00D;
    if (*username) {
        do {
            base = 0x100000001B3 * (base ^ *username++);
        } while (*username);
    }
    return base;
}

int Activator::GetEntityNumber(int a, int d, int e) {
    return aniketos_reg_entity_number(a, d, e);
}

bool ParseAccountID(const std::string& text, uint64_t& account_id) {
    account_id = 0;
    size_t begin = 0;
    size_t end = text.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(text[begin])))
        ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])))
        --end;
    if (end - begin >= 2 && text[begin] == '0' &&
        (text[begin + 1] == 'x' || text[begin + 1] == 'X'))
        begin += 2;
    if (end - begin != 16)
        return false;

    uint64_t value = 0;
    for (size_t i = begin; i < end; ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        int digit = 0;
        if (c >= '0' && c <= '9')
            digit = c - '0';
        else if (c >= 'a' && c <= 'f')
            digit = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F')
            digit = c - 'A' + 10;
        else
            return false;
        value = (value << 4) | static_cast<uint64_t>(digit);
    }
    if (value == 0)
        return false;
    account_id = value;
    return true;
}

std::string FormatAccountID(uint64_t account_id) {
    char text[17] = {};
    std::snprintf(text, sizeof(text), "%016llX",
                  static_cast<unsigned long long>(account_id));
    return text;
}
