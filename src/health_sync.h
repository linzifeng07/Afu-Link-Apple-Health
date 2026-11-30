#pragma once
#include <Arduino.h>
class WebServer;
namespace health_sync {
bool begin();
void routes(WebServer &web);
}
