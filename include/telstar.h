// Telstar VGA32 - lógica de juego y vídeo (C++ portable, sin dependencias de Arduino)
//
// Unidades internas = las del AY-3-8500:
//   X : píxeles de chip (reloj de 2 MHz)   Y : líneas de vídeo   t : fotogramas a 60 Hz
#pragma once
#include <stdint.h>

namespace telstar {

constexpr int SCREEN_W = 320;
constexpr int SCREEN_H = 240;

enum Game  : uint8_t { TENNIS, SOCCER, SQUASH, HANDBALL };
enum Sound : uint8_t { SND_NONE, SND_WALL, SND_BAT, SND_SCORE };   // ordenados por prioridad

struct Options {
  bool smallBats   = false;
  bool fastBall    = false;
  bool fourAngles  = false;
  bool manualServe = false;
  bool poace       = false;   // ángulos y velocidad del Python de POACE
};

struct Bat { int16_t x, top, h; uint8_t side; };

// Foto inmutable que consume la interrupción de vídeo
struct Scene {
  uint8_t game;
  bool    ballVisible;
  int16_t ballX, ballY;
  uint8_t nBats;
  Bat     bats[4];
  uint8_t score[2];
};

class Telstar {
public:
  Options opt;

  void  reset();                       // marcador a cero y saque nuevo
  void  setGame(Game g);
  Game  game() const { return m_game; }
  void  serve();                       // solo actúa con saque manual

  // Posición de la pala: 0.0 = arriba del todo, 1.0 = abajo del todo
  void  setPaddle(int player, float pos);
  float paddle(int player) const { return m_pos[player]; }

  int   activePlayer() const;          // jugador al que le toca (para el ratón)
  bool  over() const { return m_score[0] >= 15 || m_score[1] >= 15; }
  int   score(int p) const { return m_score[p]; }

  Sound update();                      // avanza un fotograma
  void  snapshot(Scene & s) const;

private:
  int  batHeight() const { return opt.smallBats ? 15 : 28; }
  int  batTop(int player) const;
  int  buildBats(Bat * out) const;
  bool tryHit(float prevX);

  Game    m_game = TENNIS;
  float   m_x = 97, m_y = 229, m_vx = -1, m_vy = -1;
  float   m_pos[2] = { 0.5f, 0.5f };
  uint8_t m_score[2] = { 0, 0 };
  uint8_t m_turn = 0;
  bool    m_held = false;              // esperando saque manual
};

// Dibuja la línea y (0..239) en dest[0..319]. xorMask: 2 con FabGL (VGA_PIXELINROW), 0 en PC.
void renderLine(const Scene & s, int y, uint8_t * dest, uint8_t fg, uint8_t bg, int xorMask);

}
