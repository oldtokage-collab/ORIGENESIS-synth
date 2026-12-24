// The tilt of the device (v0.98.7, SPEC 13, UI_SPEC 13 / 14): what the IMU's
// angles become before they reach the tilt sources (ImuTiltX / Y), and the
// performance switches on it: ON / OFF (fn+G), HOLD (fn+V). Platform
// independent: the platform hands the filtered angles in degrees (X: the
// right side down +, Y: the far side down +), the simulator never does (the
// PAD stands in).
#pragma once

namespace og::ui {

// Degrees of tilt (already less the calibrated centre) to -1 .. 1: the dead
// zone (`deadPct` % of the range around 0 gives 0, the rest is stretched to
// the full range), the curve (EXP: squared, gentle near the centre) and the
// sensitivity (x1.0: kTiltFullDeg to the end).
inline constexpr float kTiltFullDeg = 35.0f;  // MORPHASE: about 35 degrees for the whole range
float shapeTilt(float deg, float sens, int deadPct, bool exp);

class Tilt {
 public:
  static constexpr double kRampMs = 200.0;  // OFF: back to the centre in 0.2 s (and back on, HOLD let go)

  // v0.98.7.1: each axis on its own (0 = X, 1 = Y), as C.P.S.: fn+G / fn+V
  // ON / OFF, fn+Shift+G / fn+Shift+V HOLD.
  bool on(int axis) const { return ax_[axis & 1].on; }
  bool hold(int axis) const { return ax_[axis & 1].hold; }
  void setOn(int axis, bool on, double ms);
  void setHold(int axis, bool hold, double ms);
  // Every frame: the live value (-1 .. 1, shaped); x() / y() then give what
  // the sources get: the live value, 0 while OFF, the held value while HOLD,
  // ramping for kRampMs after a switch.
  void update(float liveX, float liveY, double ms);
  float x() const { return ax_[0].v; }
  float y() const { return ax_[1].v; }

 private:
  struct Axis {
    bool on = true, hold = false;
    float v = 0.0f, held = 0.0f, from = 0.0f;
    double rampStart = -1.0e9;
    void update(float live, double ms);
  };
  Axis ax_[2];
};

// v0.98.7: the device's tilt from the BMI270's accelerometer and gyroscope
// (a complementary filter), and the shake. Platform independent so the tests
// can run it; the device's IMU thread (platform/zero/imu_thread.h) feeds it.
struct ImuSample {
  float ax = 0.0f, ay = 0.0f, az = 0.0f;  // the chip's axes, m/s^2 (flat: az = +g)
  float gx = 0.0f, gy = 0.0f, gz = 0.0f;  // the chip's axes, rad/s
};

class TiltFilter {
 public:
  // SMOOTH 0 LOW, 1 MID, 2 HIGH: how long the accelerometer takes to pull
  // the gyroscope's angle back (about 0.09 / 0.24 / 0.66 s at 100 Hz).
  void setSmooth(int level);
  void reset();
  void step(const ImuSample& s, float dt);  // dt in seconds
  // Degrees of the device (the chip is turned 90 degrees in it, SPEC 19):
  // X: the right side down +, Y: the far side down +.
  float x() const { return x_; }
  float y() const { return y_; }
  float shake() const { return shake_; }  // 0 .. 1 = 0 .. 2 g away from the slow acceleration
  // The gyroscope's sign as found from the accelerometer (+1 as derived, -1
  // flipped), 0 while not yet sure.
  int gyroSign() const { return signSure_ ? gyroSign_ : 0; }
  // The device's angles from the accelerometer alone (degrees).
  static void accelAngles(const ImuSample& s, float& x, float& y);

 private:
  float alpha_ = 0.96f;
  float x_ = 0.0f, y_ = 0.0f;
  bool started_ = false;
  int warm_ = 0;                       // samples into the start (the bias first guessed)
  float bx_ = 0.0f, by_ = 0.0f;        // gyroscope bias, rad/s (chip x / y)
  float lax_ = 0.0f, lay_ = 0.0f, laz_ = 0.0f;  // the slow acceleration (shake)
  float shake_ = 0.0f;
  float prevAx_ = 0.0f, prevAy_ = 0.0f;  // the accelerometer's angle a sample before (the sign check)
  double agree_ = 0.0;                   // the gyro's rate times the accelerometer's, summed
  int gyroSign_ = 1;
  bool signSure_ = false;
};

}  // namespace og::ui
