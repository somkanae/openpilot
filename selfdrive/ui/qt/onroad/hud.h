#pragma once

#include <QPainter>
#include "selfdrive/ui/ui.h"

class HudRenderer : public QObject {
  Q_OBJECT

public:
  HudRenderer();
  void updateState(const UIState &s);
  void draw(QPainter &p, const QRect &surface_rect);

private:
  void drawSetSpeed(QPainter &p, const QRect &surface_rect);
  void drawCurrentSpeed(QPainter &p, const QRect &surface_rect);
  void drawSteeringAngle(QPainter &p, const QRect &surface_rect);
  void drawEngineRpm(QPainter &p, const QRect &surface_rect);
  void drawDeviceTemp(QPainter &p, const QRect &surface_rect);
  void drawEngineTemp(QPainter &p, const QRect &surface_rect);
  void drawLeadDistance(QPainter &p, const QRect &surface_rect);
  void drawClock(QPainter &p, const QRect &surface_rect);
  void drawGpsSpeed(QPainter &p, const QRect &surface_rect);
  void drawText(QPainter &p, int x, int y, const QString &text, int alpha = 255);

  float speed = 0;
  float engine_rpm = 0;
  float device_temp = 0;
  float engine_temp = 0;
  float steering_angle = 0;
  float lead_distance = 0;
  bool lead_visible = false;
  QString clock_time;
  QString clock_ampm;
  float gps_speed = 0;
  bool gps_valid = false;
  bool clock_valid = false;          // set once a GPS fix gave us the time
  int64_t gps_clock_offset_ms = 0;   // GPS UTC minus the device clock
  float set_speed = 0;
  bool is_cruise_set = false;
  bool is_cruise_available = true;
  bool is_metric = false;
  bool v_ego_cluster_seen = false;
  int status = STATUS_DISENGAGED;
};
