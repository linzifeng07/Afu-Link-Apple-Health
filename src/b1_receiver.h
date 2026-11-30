#pragma once
#include <Arduino.h>
class BLEClient;
namespace b1 {
bool receive(BLEClient &client, void (*onSubscribed)());
String diagnostics();
}
