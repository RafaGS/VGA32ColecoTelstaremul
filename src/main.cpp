/* Telstar VGA32 - Coleco Telstar (AY-3-8500) para TTGO VGA32 v1.4 con FabGL
 *
 * Salida:   VGA 320x240@60, sonido por GPIO25
 * Entrada:  teclado PS/2, ratón PS/2 (opcional) y potenciómetros en J2 (opcionales)
 * Controles: ver README.md
 */
#include <Arduino.h>
#include "fabgl.h"
#include "telstar.h"

using fabgl::VirtualKey;
// (FabGL tiene su propio fabgl::Scene: los tipos de telstar:: van siempre cualificados)

// Potenciómetros de 10k lineales: extremos a 3V3 y GND, cursor al pin (ADC1)
#define PIN_POT1  34
#define PIN_POT2  39

#define SAMPLE_RATE 16000

fabgl::VGADirectController DisplayController;
fabgl::PS2Controller       PS2Controller;
SoundGenerator             soundGenerator;
SquareWaveformGenerator    square;

static constexpr int scanlinesPerCallback = 2;   // 240 debe ser divisible por este valor

static TaskHandle_t  mainTaskHandle;
static telstar::Telstar emu;
static telstar::Scene         scenes[2];
static const telstar::Scene * volatile frontScene = &scenes[0];
static uint8_t       fgPix, bgPix;

static bool usePots = false;
static bool p1Up, p1Down, p2Up, p2Down;
static int  soundFrames = 0;
static bool waiting = true;     // al encender: 0-0 y sin bola hasta la primera tecla

// **************************************************************************************************
void IRAM_ATTR drawScanline(void * arg, uint8_t * dest, int scanLine)
{
  const telstar::Scene & s = *frontScene;
  for (int i = 0; i < scanlinesPerCallback; ++i) {
    telstar::renderLine(s, scanLine, dest, fgPix, bgPix, 2);      // 2 = orden de píxel de VGA_PIXELINROW
    ++scanLine;
    dest += telstar::SCREEN_W;
  }
  if (scanLine == telstar::SCREEN_H) vTaskNotifyGiveFromISR(mainTaskHandle, NULL);
}

// **************************************************************************************************
static void beep(telstar::Sound s)
{
  // AY-3-8500: 976 / 488 / 1950 Hz, 32 ms.  WAV de POACE: 1000 / 496 / 1984 Hz, ~50 ms
  static const uint16_t chip[]  = { 0,  488,  976, 1953 };
  static const uint16_t poace[] = { 0,  496, 1000, 1984 };
  square.setFrequency(emu.opt.poace ? poace[s] : chip[s]);
  square.enable(true);
  soundFrames = emu.opt.poace ? 3 : 2;
}

static void onKey(VirtualKey key, bool down)
{
  switch (key) {                       // teclas mantenidas
    case VirtualKey::VK_w: case VirtualKey::VK_W: p1Up   = down; return;
    case VirtualKey::VK_s: case VirtualKey::VK_S: p1Down = down; return;
    case VirtualKey::VK_UP:           p2Up   = down; return;
    case VirtualKey::VK_DOWN:         p2Down = down; return;
    default: break;
  }
  if (!down) return;

  telstar::Options & o = emu.opt;
  switch (key) {
    // juego
    case VirtualKey::VK_F1: case VirtualKey::VK_KP_1: case VirtualKey::VK_KP_END:      emu.setGame(telstar::TENNIS);   break;
    case VirtualKey::VK_F2: case VirtualKey::VK_KP_2: case VirtualKey::VK_KP_DOWN:     emu.setGame(telstar::SOCCER);   break;
    case VirtualKey::VK_F3: case VirtualKey::VK_KP_3: case VirtualKey::VK_KP_PAGEDOWN: emu.setGame(telstar::HANDBALL); break;
    case VirtualKey::VK_F4: case VirtualKey::VK_KP_4: case VirtualKey::VK_KP_LEFT:     emu.setGame(telstar::SQUASH);   break;
    // dificultad (como en POACE)
    case VirtualKey::VK_1: o.smallBats = false; o.fastBall = false; break;
    case VirtualKey::VK_2: o.smallBats = true;  o.fastBall = false; break;
    case VirtualKey::VK_3: o.smallBats = false; o.fastBall = true;  break;
    // interruptores sueltos del chip
    case VirtualKey::VK_b: case VirtualKey::VK_B: o.smallBats  = !o.smallBats;  break;
    case VirtualKey::VK_v: case VirtualKey::VK_V: o.fastBall   = !o.fastBall;   break;
    case VirtualKey::VK_a: case VirtualKey::VK_A: o.fourAngles = !o.fourAngles; break;
    case VirtualKey::VK_m: case VirtualKey::VK_M: o.manualServe = !o.manualServe; emu.reset(); break;
    case VirtualKey::VK_RETURN: case VirtualKey::VK_KP_ENTER: emu.serve(); break;
    case VirtualKey::VK_SPACE:  emu.reset(); break;
    case VirtualKey::VK_F5:     o.poace = !o.poace; emu.reset(); break;
    case VirtualKey::VK_F6:     usePots = !usePots; break;
    default: break;
  }
  Serial.printf("juego=%d palas=%s bola=%s angulos=%d saque=%s modo=%s control=%s\n",
                (int)emu.game(), o.smallBats ? "cortas" : "largas", o.fastBall ? "rapida" : "lenta",
                o.fourAngles ? 4 : 2, o.manualServe ? "manual" : "auto",
                o.poace ? "POACE" : "chip", usePots ? "potenciometros" : "teclado/raton");
}

static float readPot(int pin, float prev)
{
  int a = analogRead(pin), b = analogRead(pin), c = analogRead(pin);
  int med = max(min(a, b), min(max(a, b), c));           // mediana de 3
  return prev + (med / 4095.0f - prev) * 0.5f;           // filtro suave
}

static void readControls()
{
  auto kbd = PS2Controller.keyboard();
  while (kbd->virtualKeyAvailable()) {
    bool down;
    VirtualKey vk = kbd->getNextVirtualKey(&down, 0);
    if (vk != VirtualKey::VK_NONE) {
      if (down) waiting = false;
      onKey(vk, down);
    }
  }

  float p1 = emu.paddle(0), p2 = emu.paddle(1);
  if (usePots) {
    p1 = readPot(PIN_POT1, p1);
    p2 = readPot(PIN_POT2, p2);
  } else {
    const float step = (emu.opt.fastBall ? 8 : 5) / 191.0f;   // líneas por fotograma
    p1 += (p1Down - p1Up) * step;
    p2 += (p2Down - p2Up) * step;

    // ratón por turnos, como en POACE: mueve la pala del jugador al que le toca
    auto mouse = PS2Controller.mouse();
    if (mouse && mouse->isMouseAvailable()) {
      int dy = 0;
      MouseDelta d;
      while (mouse->deltaAvailable() && mouse->getNextDelta(&d, 0)) dy -= d.deltaY;
      if (emu.activePlayer() == 0) p1 += dy / 250.0f;
      else                         p2 += dy / 250.0f;
    }
  }
  emu.setPaddle(0, p1);
  emu.setPaddle(1, p2);
}

// **************************************************************************************************
void setup()
{
  Serial.begin(115200);
  delay(500);
  Serial.println("\n=== Telstar VGA32 (AY-3-8500) ===");

  mainTaskHandle = xTaskGetCurrentTaskHandle();

  PS2Controller.begin(PS2Preset::KeyboardPort0_MousePort1, KbdMode::CreateVirtualKeysQueue);

  soundGenerator.attach(&square);
  square.setSampleRate(SAMPLE_RATE);
  square.enable(false);
  soundGenerator.play(true);

  emu.reset();
  emu.snapshot(scenes[0]);
  scenes[0].ballVisible = false;

  DisplayController.begin();
  DisplayController.setScanlinesPerCallBack(scanlinesPerCallback);
  DisplayController.setDrawScanlineCallback(drawScanline);
  // los colores deben existir antes de la primera interrupción
  DisplayController.setResolution(QVGA_320x240_60Hz);
  fgPix = DisplayController.createRawPixel(RGB222(3, 3, 3));
  bgPix = DisplayController.createRawPixel(RGB222(0, 0, 0));
}

void loop()
{
  static int back = 1;

  ulTaskNotifyTake(pdTRUE, portMAX_DELAY);       // fin de fotograma (60 Hz)

  frontScene = &scenes[back];                    // publica lo calculado en el fotograma anterior
  back ^= 1;

  if (soundFrames > 0 && --soundFrames == 0) square.enable(false);

  readControls();
  const telstar::Sound s = waiting ? telstar::SND_NONE : emu.update();
  if (s != telstar::SND_NONE) beep(s);

  emu.snapshot(scenes[back]);
  if (waiting) scenes[back].ballVisible = false;
}
