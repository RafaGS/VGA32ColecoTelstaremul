// Pruebas en PC:  g++ -std=c++17 -O2 -Iinclude src/telstar.cpp tools/host_test.cpp -o host_test && ./host_test
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <set>
#include "telstar.h"
using namespace telstar;
static int fails = 0;
#define CHECK(c, m) do { if (c) printf("ok    %s\n", m); else { printf("FALLO %s\n", m); ++fails; } } while (0)

static void dump(const Scene & s, const char * name)
{
  FILE * f = fopen(name, "wb"); fprintf(f, "P5 320 240 255\n");
  uint8_t line[320];
  for (int y = 0; y < 240; ++y) { renderLine(s, y, line, 255, 0, 0); fwrite(line, 1, 320, f); }
  fclose(f);
}

int main()
{
  // trazado estático con las mismas posiciones de pala que la simulación del chip
  const char * names[] = { "tenis", "futbol", "squash", "practica" };
  for (int g = 0; g < 4; ++g) {
    Telstar t; t.setGame((Game)g); Scene s; t.snapshot(s);
    for (int i = 0; i < s.nBats; ++i) s.bats[i].top = (g == 3 || s.bats[i].side == 0) ? 100 : 150;
    s.ballVisible = false;
    char fn[64]; snprintf(fn, 64, "%s.pgm", names[g]); dump(s, fn);
  }

  // velocidades y ángulos: valores que puede tomar el desplazamiento por fotograma
  for (int fast = 0; fast < 2; ++fast)
    for (int four = 0; four < 2; ++four) {
      std::set<int> vy, vx; srand(1);
      Telstar t; t.opt.fastBall = fast; t.opt.fourAngles = four; t.reset();
      Scene a, b; t.snapshot(a);
      float o[2] = { 0, 0 };
      for (int f = 0; f < 40000; ++f) {
        if (f % 90 == 0) { o[0] = (rand() % 31 - 15) / 191.0f; o[1] = (rand() % 31 - 15) / 191.0f; }
        for (int p = 0; p < 2; ++p) t.setPaddle(p, (a.ballY + 2 - 42) / 191.0f + o[p]);
        if (t.over()) t.reset();
        Sound snd = t.update(); t.snapshot(b);
        if (snd == SND_NONE && a.ballVisible && b.ballVisible) { vx.insert(abs(b.ballX - a.ballX)); vy.insert(abs(b.ballY - a.ballY)); }
        a = b;
      }
      std::set<int> wantVy = four ? (fast ? std::set<int>{2,5} : std::set<int>{1,3}) : std::set<int>{fast ? 2 : 1};
      bool vyOk = true; for (int v : wantVy) vyOk &= vy.count(v) > 0;
      char m[96]; snprintf(m, 96, "bola %s, %d angulos: vx y vy como el chip", fast ? "rapida" : "lenta", four ? 4 : 2);
      CHECK(vx == std::set<int>{fast ? 2 : 1} && vyOk, m);
    }

  // sin palas: tantos alternando lado segun hacia donde vaya la bola, partida hasta 15
  {
    Telstar t; t.reset(); int frames = 0, points = 0, last = 0, period = 0;
    while (!t.over() && frames < 20000) {
      t.setPaddle(0, 0); t.setPaddle(1, 0);
      Scene sc; t.snapshot(sc);
      if (t.update() == SND_SCORE) { if (points) period = frames - last; last = frames; ++points; }
      ++frames;
    }
    CHECK(t.over() && (t.score(0) == 15 || t.score(1) == 15), "la partida acaba a 15");
    CHECK(period == 128 || period == 256, "periodo entre saques multiplo de 128 fotogramas");
    const int a = t.score(0), b = t.score(1); int bats = 0, beeps = 0;
    for (int f = 0; f < 2000; ++f) { Sound x = t.update(); bats += x == SND_BAT; beeps += x == SND_SCORE; }
    CHECK(bats == 0 && t.score(0) == a && t.score(1) == b, "tras 15 no hay mas golpes ni tantos");
    CHECK(beeps > 0, "tras 15 sigue pitando al salir la bola");
  }

  // squash: quien falla recibe el siguiente saque
  {
    Telstar t; t.setGame(SQUASH);
    int hits = 0;
    for (int f = 0; f < 3000; ++f) {
      Scene s; t.snapshot(s);
      t.setPaddle(0, 0);                                  // jugador 1 ausente
      t.setPaddle(1, (s.ballY + 2 - 42) / 191.0f);        // jugador 2 sigue la bola
      hits += t.update() == SND_BAT;
    }
    CHECK(hits == 0 && t.score(1) == 15, "squash: el turno se queda en quien falla");
  }

  // handball: un solo jugador, mando derecho
  {
    Telstar t; t.setGame(HANDBALL);
    int hits = 0;
    for (int f = 0; f < 3000; ++f) {
      Scene s; t.snapshot(s);
      t.setPaddle(0, 0);
      t.setPaddle(1, (s.ballY + 2 - 42) / 191.0f);
      hits += t.update() == SND_BAT;
    }
    CHECK(hits > 5 && t.score(0) == 0 && t.activePlayer() == 1, "handball: juega el mando derecho");
  }

  // saque manual
  {
    Telstar t; t.opt.manualServe = true; t.reset(); Scene s;
    for (int f = 0; f < 600; ++f) t.update();
    t.snapshot(s); CHECK(!s.ballVisible && t.score(0) + t.score(1) == 0, "saque manual: espera");
    t.serve(); for (int f = 0; f < 10; ++f) t.update();
    t.snapshot(s); CHECK(s.ballVisible, "saque manual: la bola entra al sacar");
  }
  printf("%d fallos\n", fails);
  return fails != 0;
}
