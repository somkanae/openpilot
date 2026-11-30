#include "selfdrive/ui/qt/onroad/hud.h"

#include <cmath>

#include <QDateTime>
#include <QLocale>

#include "selfdrive/ui/qt/onroad/buttons.h"
#include "selfdrive/ui/qt/util.h"

constexpr int SET_SPEED_NA = 255;
constexpr int TH_UTC_OFFSET_S = 7 * 3600;  // device clock is UTC (/data/etc/localtime is empty), show Thai time

HudRenderer::HudRenderer() {}

void HudRenderer::updateState(const UIState &s) {
  is_metric = s.scene.is_metric;
  status = s.status;

  const SubMaster &sm = *(s.sm);
  device_temp = sm["deviceState"].getDeviceState().getMaxTempC();


  // GPS speed: ubloxd publishes gpsLocationExternal, qcomgpsd publishes gpsLocation (only one runs)
  gps_valid = false;
  for (const char *name : {"gpsLocationExternal", "gpsLocation"}) {
    if (!sm.alive(name)) continue;
    const auto event = sm[name];
    const auto gps = event.isGpsLocationExternal() ? event.getGpsLocationExternal() : event.getGpsLocation();
    if (!gps.getHasFix()) continue;
    gps_valid = true;
    gps_speed = std::max<float>(0.0f, gps.getSpeed() * (is_metric ? MS_TO_KPH : MS_TO_MPH));
    // the device clock can be wrong until it syncs, so the clock runs on GPS time (kept after the fix is lost)
    const int64_t gps_ms = gps.getUnixTimestampMillis();
    if (gps_ms > 1700000000000LL) {  // sanity: after Nov 2023
      gps_clock_offset_ms = gps_ms - QDateTime::currentMSecsSinceEpoch();
      clock_valid = true;
    }
    break;
  }

  if (clock_valid) {
    const QTime now = QDateTime::fromMSecsSinceEpoch(QDateTime::currentMSecsSinceEpoch() + gps_clock_offset_ms, Qt::UTC)
                        .addSecs(TH_UTC_OFFSET_S).time();
    const int hour12 = now.hour() % 12 == 0 ? 12 : now.hour() % 12;
    clock_time = QString("%1:%2").arg(hour12).arg(now.minute(), 2, 10, QChar('0'));
    clock_ampm = now.hour() < 12 ? "AM" : "PM";
  }
  if (sm.rcv_frame("carState") < s.scene.started_frame) {
    is_cruise_set = false;
    set_speed = SET_SPEED_NA;
    speed = 0.0;
    engine_rpm = 0.0;
    engine_temp = 0.0;
    steering_angle = 0.0;
    lead_visible = false;
    return;
  }

  const auto &controls_state = sm["controlsState"].getControlsState();
  const auto &car_state = sm["carState"].getCarState();

  // Handle older routes where vCruiseCluster is not set
  set_speed = car_state.getVCruiseCluster() == 0.0 ? controls_state.getVCruiseDEPRECATED() : car_state.getVCruiseCluster();
  is_cruise_set = set_speed > 0 && set_speed != SET_SPEED_NA;
  is_cruise_available = set_speed != -1;

  if (is_cruise_set && !is_metric) {
    set_speed *= KM_TO_MILE;
  }

  // Handle older routes where vEgoCluster is not set
  v_ego_cluster_seen = v_ego_cluster_seen || car_state.getVEgoCluster() != 0.0;
  float v_ego = v_ego_cluster_seen ? car_state.getVEgoCluster() : car_state.getVEgo();
  speed = std::max<float>(0.0f, v_ego * (is_metric ? MS_TO_KPH : MS_TO_MPH));
  engine_rpm = std::max<float>(0.0f, car_state.getEngineRpmDEPRECATED());
  engine_temp = car_state.getGasDEPRECATED();  // coolant temp, see honda carstate
  steering_angle = car_state.getSteeringAngleDeg();  // left positive

  const auto &lead_one = sm["radarState"].getRadarState().getLeadOne();
  lead_visible = sm.alive("radarState") && lead_one.getStatus();
  lead_distance = lead_one.getDRel();
}

void HudRenderer::draw(QPainter &p, const QRect &surface_rect) {
  p.save();

  // Draw header gradient
  QLinearGradient bg(0, UI_HEADER_HEIGHT - (UI_HEADER_HEIGHT / 2.5), 0, UI_HEADER_HEIGHT);
  bg.setColorAt(0, QColor::fromRgbF(0, 0, 0, 0.45));
  bg.setColorAt(1, QColor::fromRgbF(0, 0, 0, 0));
  p.fillRect(0, 0, surface_rect.width(), UI_HEADER_HEIGHT, bg);


  if (is_cruise_available) {
    drawSetSpeed(p, surface_rect);
  }
  drawClock(p, surface_rect);
  drawGpsSpeed(p, surface_rect);
  drawCurrentSpeed(p, surface_rect);
  drawSteeringAngle(p, surface_rect);
  drawEngineRpm(p, surface_rect);
  drawDeviceTemp(p, surface_rect);
  drawLeadDistance(p, surface_rect);
  drawEngineTemp(p, surface_rect);

  p.restore();
}

void HudRenderer::drawSetSpeed(QPainter &p, const QRect &surface_rect) {
  // Draw outer box + border to contain set speed
  const QSize default_size = {172, 204};
  QSize set_speed_size = is_metric ? QSize(200, 204) : default_size;
  QRect set_speed_rect(QPoint(60 + (default_size.width() - set_speed_size.width()) / 2, 45), set_speed_size);

  // Draw set speed box
  p.setPen(QPen(QColor(255, 255, 255, 75), 6));
  p.setBrush(QColor(0, 0, 0, 166));
  p.drawRoundedRect(set_speed_rect, 32, 32);

  // Colors based on status
  QColor max_color = QColor(0xa6, 0xa6, 0xa6, 0xff);
  QColor set_speed_color = QColor(0x72, 0x72, 0x72, 0xff);
  if (is_cruise_set) {
    set_speed_color = QColor(255, 255, 255);
    if (status == STATUS_DISENGAGED) {
      max_color = QColor(255, 255, 255);
    } else if (status == STATUS_OVERRIDE) {
      max_color = QColor(0x91, 0x9b, 0x95, 0xff);
    } else {
      max_color = QColor(0x80, 0xd8, 0xa6, 0xff);
    }
  }

  // Draw "MAX" text
  p.setFont(InterFont(40, QFont::DemiBold));
  p.setPen(max_color);
  p.drawText(set_speed_rect.adjusted(0, 27, 0, 0), Qt::AlignTop | Qt::AlignHCenter, tr("MAX"));

  // Draw set speed
  QString setSpeedStr = is_cruise_set ? QString::number(std::nearbyint(set_speed)) : "–";
  p.setFont(InterFont(90, QFont::Bold));
  p.setPen(set_speed_color);
  p.drawText(set_speed_rect.adjusted(0, 77, 0, 0), Qt::AlignTop | Qt::AlignHCenter, setSpeedStr);
}

void HudRenderer::drawCurrentSpeed(QPainter &p, const QRect &surface_rect) {
  QString speedStr = QString::number(std::nearbyint(speed));

  p.setFont(InterFont(176, QFont::Bold));
  drawText(p, surface_rect.center().x(), 210, speedStr);

  p.setFont(InterFont(66));
  drawText(p, surface_rect.center().x(), 290, is_metric ? tr("km/h") : tr("mph"), 200);
}

static int maxDigitWidth(const QFontMetrics &fm) {
  int digit_w = 0;
  for (char c = '0'; c <= '9'; c++) digit_w = std::max(digit_w, fm.horizontalAdvance(QChar(c)));
  return digit_w;
}

// Draw text right-aligned at right_x, with every digit in a fixed-width cell so values don't jitter
static void drawFixedDigits(QPainter &p, int right_x, int baseline, const QString &text) {
  const QFontMetrics fm = p.fontMetrics();
  const int digit_w = maxDigitWidth(fm);
  int x = right_x;
  for (int i = text.size() - 1; i >= 0; i--) {
    const QChar ch = text[i];
    const int cell_w = ch.isDigit() ? digit_w : fm.horizontalAdvance(ch);
    x -= cell_w;
    p.drawText(x + (cell_w - fm.horizontalAdvance(ch)) / 2, baseline, QString(ch));
  }
}

void HudRenderer::drawSteeringAngle(QPainter &p, const QRect &surface_rect) {
  p.setFont(InterFont(60, QFont::Bold));
  p.setPen(QColor(255, 255, 255));
  const QFontMetrics fm = p.fontMetrics();
  // one line above the rpm, right-aligned with it
  const int baseline = surface_rect.center().y() + (fm.ascent() - fm.descent()) / 2 - fm.height();

  // every column is fixed: word starts at word_x, digits sit in 3 cells, degree mark stays put
  const QString degree = QString::fromUtf8("°");
  const int right_x = surface_rect.right() - 60;
  const int digits_right_x = right_x - fm.horizontalAdvance(degree);
  const int word_x = digits_right_x - 3 * maxDigitWidth(fm) - fm.horizontalAdvance("Right ");

  if (std::abs(steering_angle) < 1.0f) {
    p.drawText(word_x, baseline, "Center");
    return;
  }
  p.drawText(word_x, baseline, steering_angle > 0 ? "Left" : "Right");
  drawFixedDigits(p, digits_right_x, baseline, QString::number((int)std::nearbyint(std::abs(steering_angle))));
  p.drawText(digits_right_x, baseline, degree);
}

void HudRenderer::drawEngineRpm(QPainter &p, const QRect &surface_rect) {
  p.setFont(InterFont(60, QFont::Bold));
  p.setPen(QColor(255, 255, 255));
  const QFontMetrics fm = p.fontMetrics();
  const int baseline = surface_rect.center().y() + (fm.ascent() - fm.descent()) / 2;

  const QString unit = " rpm";
  const int unit_x = surface_rect.right() - 60 - fm.horizontalAdvance(unit);
  p.drawText(unit_x, baseline, unit);
  drawFixedDigits(p, unit_x, baseline, QLocale(QLocale::English).toString((int)std::nearbyint(engine_rpm)));
}

void HudRenderer::drawDeviceTemp(QPainter &p, const QRect &surface_rect) {
  p.setFont(InterFont(60, QFont::Bold));
  p.setPen(QColor(255, 255, 255));
  const QFontMetrics fm = p.fontMetrics();
  const int baseline = surface_rect.center().y() + (fm.ascent() - fm.descent()) / 2;

  // reserve 3 digit cells so the unit stays put
  const int unit_x = surface_rect.left() + 60 + 3 * maxDigitWidth(fm);
  drawFixedDigits(p, unit_x, baseline, QString::number((int)std::nearbyint(device_temp)));
  p.drawText(unit_x, baseline, QString::fromUtf8(" °C"));
}

void HudRenderer::drawLeadDistance(QPainter &p, const QRect &surface_rect) {
  if (!lead_visible) return;

  p.setFont(InterFont(60, QFont::Bold));
  p.setPen(QColor(255, 255, 255));
  const QFontMetrics fm = p.fontMetrics();
  // bottom right, just left of the driver monitoring icon (RHD: centered at width - offset, height - offset)
  const int offset = UI_BORDER_SIZE + btn_size / 2;
  const int icon_cx = surface_rect.width() - offset;
  const int icon_cy = surface_rect.height() - offset;
  const int baseline = icon_cy + (fm.ascent() - fm.descent()) / 2;
  const QString unit = " m";
  const int unit_x = icon_cx - btn_size / 2 - 30 - fm.horizontalAdvance(unit);
  drawFixedDigits(p, unit_x, baseline, QString::number((int)std::nearbyint(lead_distance)));
  p.drawText(unit_x, baseline, unit);
}

// box like MAX: label at the top, value on the set speed baseline in the set speed font
static void drawValueBox(QPainter &p, const QRect &rect, const QString &label, const QColor &label_color) {
  p.setPen(QPen(QColor(255, 255, 255, 75), 6));
  p.setBrush(QColor(0, 0, 0, 166));
  p.drawRoundedRect(rect, 32, 32);

  p.setFont(InterFont(40, QFont::DemiBold));
  p.setPen(label_color);
  p.drawText(rect.adjusted(0, 27, 0, 0), Qt::AlignTop | Qt::AlignHCenter, label);
}

static int maxBoxRight(bool is_metric) {
  const QSize default_size = {172, 204};
  const QSize max_size = is_metric ? QSize(200, 204) : default_size;
  return 60 + (default_size.width() - max_size.width()) / 2 + max_size.width();
}

constexpr int VALUE_BOX_PAD = 28;  // horizontal padding inside the clock / GPS boxes

void HudRenderer::drawClock(QPainter &p, const QRect &surface_rect) {
  // bottom left, same font as the set speed (90 bold), box widened to fit "12:59"
  p.setFont(InterFont(90, QFont::Bold));
  const QFontMetrics fm = p.fontMetrics();
  // always reserve 4 digit cells + colon, right-aligned, so 9:59 -> 10:00 does not shift the colon or minutes
  const int text_w = 4 * maxDigitWidth(fm) + fm.horizontalAdvance(':');
  const QSize size(std::max(200, text_w + 2 * VALUE_BOX_PAD), 204);
  const QRect rect(QPoint(60, surface_rect.bottom() - 30 - size.height()), size);

  if (!clock_valid) {  // no GPS time yet: don't show a time that may be wrong
    drawValueBox(p, rect, "TIME", QColor(0xa6, 0xa6, 0xa6, 0xff));
    p.setFont(InterFont(90, QFont::Bold));
    p.setPen(QColor(0x72, 0x72, 0x72, 0xff));
    p.drawText(rect.adjusted(0, 77, 0, 0), Qt::AlignTop | Qt::AlignHCenter, "–");
    return;
  }
  drawValueBox(p, rect, clock_ampm, QColor(255, 255, 255));  // AM/PM where "MAX" sits

  p.setFont(InterFont(90, QFont::Bold));
  p.setPen(QColor(255, 255, 255));
  const int baseline = rect.top() + 77 + fm.ascent();
  drawFixedDigits(p, rect.center().x() + text_w / 2, baseline, clock_time);
}

void HudRenderer::drawGpsSpeed(QPainter &p, const QRect &surface_rect) {
  // where the clock used to be: 30px right of MAX, same font as the set speed, box wide enough for 3 digits
  p.setFont(InterFont(90, QFont::Bold));
  const QFontMetrics fm = p.fontMetrics();
  const int text_w = 3 * maxDigitWidth(fm);
  const QSize size(std::max(200, text_w + 2 * VALUE_BOX_PAD), 204);
  const QRect rect(QPoint(maxBoxRight(is_metric) + 30, 45), size);

  drawValueBox(p, rect, "", QColor(0, 0, 0, 0));
  {
    // "GPS" with a faint unit after it, centered together where "MAX" sits
    const QFont label_font = InterFont(40, QFont::DemiBold);
    const QFont unit_font = InterFont(30, QFont::Normal);
    const QString label = "GPS";
    const QString unit = is_metric ? " km/h" : " mph";
    const int label_w = QFontMetrics(label_font).horizontalAdvance(label);
    const int unit_w = QFontMetrics(unit_font).horizontalAdvance(unit);
    const int x = rect.center().x() - (label_w + unit_w) / 2;
    const int label_baseline = rect.top() + 27 + QFontMetrics(label_font).ascent();
    p.setFont(label_font);
    p.setPen(gps_valid ? QColor(255, 255, 255) : QColor(0xa6, 0xa6, 0xa6, 0xff));
    p.drawText(x, label_baseline, label);
    p.setFont(unit_font);
    p.setPen(QColor(255, 255, 255, 110));
    p.drawText(x + label_w, label_baseline, unit);
  }

  p.setFont(InterFont(90, QFont::Bold));
  if (!gps_valid) {
    p.setPen(QColor(0x72, 0x72, 0x72, 0xff));
    p.drawText(rect.adjusted(0, 77, 0, 0), Qt::AlignTop | Qt::AlignHCenter, "–");
    return;
  }
  p.setPen(QColor(255, 255, 255));
  // always reserve 3 digit cells, right-aligned, so 99 -> 100 keeps the ones digit in place
  const int baseline = rect.top() + 77 + fm.ascent();
  drawFixedDigits(p, rect.center().x() + text_w / 2, baseline, QString::number((int)std::nearbyint(gps_speed)));
}

void HudRenderer::drawEngineTemp(QPainter &p, const QRect &surface_rect) {
  p.setFont(InterFont(60, QFont::Bold));
  p.setPen(QColor(255, 255, 255));
  const QFontMetrics fm = p.fontMetrics();
  // one line below the rpm, units right-aligned with it
  const int baseline = surface_rect.center().y() + (fm.ascent() - fm.descent()) / 2 + fm.height();

  const QString unit = QString::fromUtf8(" °C");
  const int unit_x = surface_rect.right() - 60 - fm.horizontalAdvance(unit);
  p.drawText(unit_x, baseline, unit);
  drawFixedDigits(p, unit_x, baseline, QString::number((int)std::nearbyint(engine_temp)));
}

void HudRenderer::drawText(QPainter &p, int x, int y, const QString &text, int alpha) {
  QRect real_rect = p.fontMetrics().boundingRect(text);
  real_rect.moveCenter({x, y - real_rect.height() / 2});

  p.setPen(QColor(0xff, 0xff, 0xff, alpha));
  p.drawText(real_rect.x(), real_rect.bottom(), text);
}
