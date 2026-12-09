/*
 * Team members: Debbie Elibe, Tian Yang, Zhizheng Dong
 */
#include "device_motion.h"

#include <M5Unified.h>
#include <cmath>
#include "shake_config.h"
#include "shake_detector.h"

namespace {
ShakeDetector detector;
float cached[6] = {};
uint32_t lastPoll = 0, accelAt = 0, gyroAt = 0;
bool haveAccel = false, haveGyro = false;

bool copyVector(float *destination, float x, float y, float z)
{
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return false;
    destination[0] = x; destination[1] = y; destination[2] = z;
    return true;
}
}

void device_motion_begin()
{
    detector.reset();
    haveAccel = haveGyro = false;
    lastPoll = millis() - shake_config::sampleIntervalMs;
    Serial.printf("SHAKE: IMU=%s interval=%lu ms peaks=%u threshold=%.2f g\n",
                  M5.Imu.isEnabled() ? "OK" : "UNAVAILABLE",
                  static_cast<unsigned long>(shake_config::sampleIntervalMs),
                  unsigned(shake_config::requiredPeaks), shake_config::triggerG);
}

bool device_motion_loop(uint32_t now)
{
    if (!M5.Imu.isEnabled()) { haveAccel = haveGyro = false; detector.reset(); return false; }
    if (now - lastPoll < shake_config::sampleIntervalMs) return false;
    lastPoll = now;
    const unsigned updated = M5.Imu.update();
    if (!updated) return false;
    const auto data = M5.Imu.getImuData();
    if (updated & m5::IMU_Class::sensor_mask_gyro) {
        haveGyro = copyVector(cached + 3, data.gyro.x, data.gyro.y, data.gyro.z);
        gyroAt = now;
    }
    if (!(updated & m5::IMU_Class::sensor_mask_accel)) return false;
    haveAccel = copyVector(cached, data.accel.x, data.accel.y, data.accel.z);
    accelAt = now;
    if (!haveAccel) { detector.reset(); return false; }
    return detector.update(cached[0], cached[1], cached[2], now);
}

bool device_motion_read(float values[6], uint32_t now)
{
    if (!M5.Imu.isEnabled() || !haveAccel || !haveGyro ||
        now - accelAt > shake_config::sampleMaxAgeMs || now - gyroAt > shake_config::sampleMaxAgeMs) return false;
    for (unsigned i = 0; i < 6; ++i) values[i] = cached[i];
    return true;
}
