#pragma once

#include <Arduino.h>

#include "scale_protocol.h"

namespace scale {

bool beginReceiver();
const char *receiverStatus();
String receiverDiagnostics();
Profile getProfile();
bool saveProfile(const Profile &profile);

}  // namespace scale
