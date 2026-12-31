// Telstar VGA32 - comportamiento medido sobre el netlist del AY-3-8500-1
// (MiSTer-devel/AY-3-8500-MiSTer, rtl/ay38500NTSC.v, de Cole Johnson). No se copia código.
#include <math.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include <esp_attr.h>
#define TELSTAR_IRAM IRAM_ATTR
#else
#define TELSTAR_IRAM
#define DRAM_ATTR
#endif
#include "telstar.h"

namespace telstar {

// ---- Geometría del chip -------------------------------------------------------------
constexpr int   TOP_LINE    = 42;    // borde superior (2 líneas)
constexpr int   BOTTOM_LINE = 232;   // borde inferior (2 líneas)
constexpr int   BALL_H      = 4;
constexpr int   BALL_MAX_Y  = 229;
constexpr int   LEFT_X      = 26;    // primera columna del campo
constexpr int   RIGHT_X     = 98;    // portería derecha
constexpr int   NET_X       = 62;
constexpr float X_PERIOD    = 128;   // la bola sigue girando fuera de pantalla
constexpr float X_MIN       = -2;

// ---- Paso a pantalla 320x240 --------------------------------------------------------
static inline int sx(int chipX) { return (chipX - 22) * 4 - 2; }   // 1 px de chip = 4 px
constexpr int Y_OFFSET = 17;                                       // 1 línea de chip = 1 línea

// ---- Marcador: dígitos en 5 bloques de 4 líneas, 5 columnas -------------------------
static const DRAM_ATTR uint8_t DIGITS[10][5] = {
  {0x1F,0x19,0x19,0x19,0x1F}, {0x01,0x01,0x01,0x01,0x01}, {0x1F,0x01,0x1F,0x18,0x1F},
  {0x1F,0x01,0x1F,0x01,0x1F}, {0x19,0x19,0x1F,0x01,0x01}, {0x1F,0x18,0x1F,0x01,0x1F},
  {0x1F,0x18,0x1F,0x19,0x1F}, {0x1F,0x01,0x01,0x01,0x01}, {0x1F,0x19,0x1F,0x19,0x1F},
  {0x1F,0x19,0x1F,0x01,0x1F}
};
constexpr int DIGIT_Y = 48;
static const DRAM_ATTR uint8_t SCORE_X[2] = { 48, 66 };   // columna de las decenas

// ---- Juego --------------------------------------------------------------------------
void Telstar::reset()
{
  m_score[0] = m_score[1] = 0;
  m_turn = 0;
  m_held = opt.manualServe;
  m_x = 97;  m_y = BALL_MAX_Y;
  m_vx = -1; m_vy = -1;
}

void Telstar::setGame(Game g) { m_game = g; reset(); }

void Telstar::serve()
{
  if (!m_held) return;
  m_held = false;
  m_x = m_vx < 0 ? 100 : 23;       // entra por el borde
}

void Telstar::setPaddle(int player, float pos)
{
  m_pos[player] = pos < 0 ? 0 : (pos > 1 ? 1 : pos);
}

int Telstar::batTop(int player) const
{
  // el centro de la pala recorre todo el campo
  return TOP_LINE - batHeight() / 2 + (int)lroundf(m_pos[player] * (BOTTOM_LINE + 1 - TOP_LINE));
}

int Telstar::buildBats(Bat * b) const
{
  const int16_t h = batHeight(), t0 = batTop(0), t1 = batTop(1);
  int n = 0;
  switch (m_game) {
    case TENNIS:
      b[n++] = { 28, t0, h, 0 };  b[n++] = { 96, t1, h, 1 };
      break;
    case SOCCER:                                   // portero + delantero por equipo
      b[n++] = { 28, t0, h, 0 };  b[n++] = { 80, t0, h, 0 };
      b[n++] = { 96, t1, h, 1 };  b[n++] = { 44, t1, h, 1 };
      break;
    case SQUASH:
      b[n++] = { 80, t0, h, 0 };  b[n++] = { 78, t1, h, 1 };
      break;
    case HANDBALL:
      b[n++] = { 78, t1, h, 1 };        // mando derecho, como en el Telstar
      break;
  }
  return n;
}

int Telstar::activePlayer() const
{
  if (m_game == SQUASH)   return m_turn;
  if (m_game == HANDBALL) return 1;
  return m_vx < 0 ? 0 : 1;
}

bool Telstar::tryHit(float prevX)
{
  Bat bats[4];
  const int n = buildBats(bats);
  const bool wallGame = (m_game == SQUASH || m_game == HANDBALL);

  for (int i = 0; i < n; ++i) {
    const Bat & b = bats[i];
    // cada pala solo actúa sobre la bola que va hacia su propio lado
    if (wallGame) {
      if (m_vx < 0 || (m_game == SQUASH && b.side != m_turn)) continue;
    } else {
      if ((b.side == 0) != (m_vx < 0)) continue;
    }
    const bool crossed = m_vx < 0 ? (prevX > b.x && m_x <= b.x) : (prevX < b.x && m_x >= b.x);
    if (!crossed || m_y >= b.top + b.h || m_y + BALL_H <= b.top) continue;

    const float speed = fabsf(m_vx);
    const float rel   = m_y + BALL_H / 2 - b.top;          // punto de contacto

    if (opt.poace) {                                        // ángulo continuo de ±50°
      float c = rel / (b.h / 2.0f) - 1.0f;
      c = c < -1 ? -1 : (c > 1 ? 1 : c);
      float deg = c * 50.0f;
      if (fabsf(deg) < 5.0f) deg = 0;
      m_vy = tanf(deg * (float)M_PI / 180.0f) * speed * 4;  // x4: píxel de chip más ancho
    } else {                                                // cuartos de pala
      int q = (int)floorf(rel * 4 / b.h);
      q = q < 0 ? 0 : (q > 3 ? 3 : q);
      const bool fast = opt.fastBall;
      float mag;
      if (opt.fourAngles) mag = (q == 0 || q == 3) ? (fast ? 5 : 3) : (fast ? 2 : 1);
      else                mag = fast ? 2 : 1;
      m_vy = q < 2 ? -mag : mag;
    }
    m_vx = -m_vx;
    m_x  = b.x;
    if (m_game == SQUASH) m_turn ^= 1;
    return true;
  }
  return false;
}

Sound Telstar::update()
{
  Sound snd = SND_NONE;

  // la velocidad horizontal sigue a los interruptores en caliente
  const float speed = opt.poace ? (opt.fastBall ? 2.25f : 1.125f) : (opt.fastBall ? 2.0f : 1.0f);
  m_vx = m_vx < 0 ? -speed : speed;

  const float prevX = m_x;
  m_x += m_vx;
  m_y += m_vy;

  const bool visible = !m_held && m_x >= LEFT_X - 2 && m_x <= RIGHT_X + 1;

  if (m_y <= TOP_LINE)        { m_y = TOP_LINE;   m_vy = fabsf(m_vy);  if (visible) snd = SND_WALL; }
  else if (m_y >= BALL_MAX_Y) { m_y = BALL_MAX_Y; m_vy = -fabsf(m_vy); if (visible) snd = SND_WALL; }

  if (!m_held) {
    // paredes laterales
    const bool wallGame = (m_game == SQUASH || m_game == HANDBALL);
    const bool goalPost = m_game == SOCCER && (m_y < 82 || m_y + BALL_H - 1 > 192);
    if (m_vx < 0 && prevX > LEFT_X && m_x <= LEFT_X && (wallGame || goalPost)) {
      m_x = LEFT_X;  m_vx = speed;  snd = SND_WALL;
    } else if (m_vx > 0 && prevX < RIGHT_X && m_x >= RIGHT_X && goalPost) {
      m_x = RIGHT_X; m_vx = -speed; snd = SND_WALL;
    }
    if (!over() && tryHit(prevX)) snd = SND_BAT;
  }

  // fuera de pantalla: al dar la vuelta se anota el tanto
  int missed = -1;
  if (m_x >= X_MIN + X_PERIOD) { m_x -= X_PERIOD; missed = 1; }
  else if (m_x < X_MIN)        { m_x += X_PERIOD; missed = 0; }

  if (missed >= 0 && !m_held && over()) {
    snd = SND_SCORE;                                       // tras el 15 el chip sigue pitando
  } else if (missed >= 0 && !m_held) {
    int winner = 1 - missed;
    if (m_game == SQUASH)   winner = 1 - m_turn;   // falla quien tenía el turno
    if (m_game == HANDBALL) winner = 0;            // puntos de la consola: fallos del jugador
    ++m_score[winner];
    snd = SND_SCORE;
    m_held = opt.manualServe && !over();
  }
  return snd;
}

void Telstar::snapshot(Scene & s) const
{
  s.game        = m_game;
  s.ballX       = (int16_t)lroundf(m_x);
  s.ballY       = (int16_t)lroundf(m_y);
  s.ballVisible = !m_held && s.ballX >= LEFT_X && s.ballX <= RIGHT_X;
  s.nBats       = buildBats(s.bats);
  s.score[0]    = m_score[0];
  s.score[1]    = m_score[1];
}

// ---- Vídeo (se ejecuta dentro de la interrupción) -----------------------------------
static inline void span(uint8_t * dest, int x, uint8_t color, int xorMask)
{
  for (int i = x; i < x + 4; ++i)
    if (i >= 0 && i < SCREEN_W) dest[i ^ xorMask] = color;
}

void TELSTAR_IRAM renderLine(const Scene & s, int y, uint8_t * dest, uint8_t fg, uint8_t bg, int xorMask)
{
  for (int i = 0; i < SCREEN_W; ++i) dest[i] = bg;

  const int line = y + Y_OFFSET;                       // línea de chip
  const bool wallGame = (s.game == SQUASH || s.game == HANDBALL);

  if (line >= TOP_LINE && line <= BOTTOM_LINE + 1) {
    // bordes discontinuos
    if (line <= TOP_LINE + 1 || line >= BOTTOM_LINE) {
      const int last = (s.game == SOCCER && line == BOTTOM_LINE + 1) ? RIGHT_X : 96;
      for (int x = LEFT_X; x <= last; x += 2) span(dest, sx(x), fg, xorMask);
    }
    // red
    if (!wallGame) span(dest, sx(NET_X), fg, xorMask);
    // paredes laterales (una línea sí y otra no)
    if (line & 1) {
      const bool goal = s.game == SOCCER && (line <= 81 || line >= 193);
      if (wallGame || goal) span(dest, sx(LEFT_X), fg, xorMask);
      if (goal)             span(dest, sx(RIGHT_X), fg, xorMask);
    }
  }

  // marcador
  if (line >= DIGIT_Y && line < DIGIT_Y + 20) {
    const int row = (line - DIGIT_Y) / 4;
    const int players = (s.game == HANDBALL) ? 1 : 2;
    for (int p = 0; p < players; ++p) {
      const int v = s.score[p];
      if (v >= 10) { span(dest, sx(SCORE_X[p]), fg, xorMask); span(dest, sx(SCORE_X[p] + 1), fg, xorMask); }
      const uint8_t bits = DIGITS[v % 10][row];
      for (int c = 0; c < 5; ++c)
        if (bits & (0x10 >> c)) span(dest, sx(SCORE_X[p] + 4 + c), fg, xorMask);
    }
  }

  // palas
  for (int i = 0; i < s.nBats; ++i) {
    const Bat & b = s.bats[i];
    if (line >= b.top && line < b.top + b.h) span(dest, sx(b.x), fg, xorMask);
  }

  // bola
  if (s.ballVisible && line >= s.ballY && line < s.ballY + BALL_H) span(dest, sx(s.ballX), fg, xorMask);
}

}
