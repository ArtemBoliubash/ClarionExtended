// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "ClaireonSettings.h"

UClaireonSettings::UClaireonSettings()
{
    DisabledPIENetModes.Add(TEXT("Standalone"));
    DisabledPIENetModes.Add(TEXT("ListenServer"));
}

const UClaireonSettings* UClaireonSettings::Get()
{
    return GetDefault<UClaireonSettings>();
}
