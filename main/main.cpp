#include <stdio.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h" 
#include "esp_timer.h" 

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#include "canvas.hpp"
#include "storage.hpp"
#include "net.hpp"

/* Wiring Config */
#define ADC_UNIT       ADC_UNIT_1
#define JOY_X_CHAN     ADC_CHANNEL_3
#define JOY_Y_CHAN     ADC_CHANNEL_4

#define BTN_DRAW_PIN   8  // Hold to draw/erase            (B4)
#define BTN_COLOR_PIN  7  // Press=Toggle Palette, Hold=Color Wheel  (B1)
#define BTN_UNDO_PIN   2  // Press=UNDO, Hold=CLEAR        (B3)
#define BTN_TOOL_PIN   1  // Press=Cycle, Hold=Toggle Brush/Eraser   (B2)
#define BTN_JOY_PIN    6  // Press=Toggle Brush/Eraser     (B5)
#define BTN_MENU_PIN   36 // Nothing on it yet             (SW6)
#define BTN_SPARE_PIN  35 // Nothing on it yet             (SW7)

/* Display Config */
class LGFX : public lgfx::LGFX_Device {
    lgfx::Panel_ILI9486 _panel_instance;
    lgfx::Bus_SPI       _bus_instance;
public:
    LGFX(void) {
        {
            auto cfg = _bus_instance.config();
            cfg.spi_host = SPI2_HOST;
            cfg.spi_mode = 0;
            cfg.freq_write = 40000000; 
            cfg.freq_read  = 16000000;
            cfg.use_lock   = true;
            cfg.dma_channel = 1;
            cfg.pin_sclk = 12; 
            cfg.pin_mosi = 11; 
            cfg.pin_miso = -1; 
            cfg.pin_dc   = 9;
            _bus_instance.config(cfg);
            _panel_instance.setBus(&_bus_instance);
        }
        {
            auto cfg = _panel_instance.config();
            cfg.pin_cs   = 10;
            cfg.pin_rst  = 14;
            cfg.panel_width  = 320; 
            cfg.panel_height = 480;
            cfg.readable = false;
            cfg.dlen_16bit = false; 
            _panel_instance.config(cfg);
        }
        setPanel(&_panel_instance);
    }
};

LGFX lcd;
LGFX_Sprite canvas(&lcd);      
LGFX_Sprite cursorSprite(&lcd); 
adc_oneshot_unit_handle_t adc1_handle;

/* Joystick Calibration */
int center_x = 2048; 
int center_y = 2048; 

void setup_inputs() {
    adc_oneshot_unit_init_cfg_t init_config = {
        .unit_id = ADC_UNIT,
        .clk_src = ADC_RTC_CLK_SRC_DEFAULT, 
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&init_config, &adc1_handle));

    adc_oneshot_chan_cfg_t config = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc1_handle, JOY_X_CHAN, &config));
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc1_handle, JOY_Y_CHAN, &config));

    gpio_config_t btn_cfg = {};
    btn_cfg.intr_type = GPIO_INTR_DISABLE;
    btn_cfg.mode = GPIO_MODE_INPUT;
    btn_cfg.pull_up_en = GPIO_PULLUP_ENABLE;
    btn_cfg.pin_bit_mask = (1ULL << BTN_DRAW_PIN) | 
                           (1ULL << BTN_UNDO_PIN) |
                           (1ULL << BTN_COLOR_PIN) |
                           (1ULL << BTN_TOOL_PIN) |
                           (1ULL << BTN_JOY_PIN) |
                           (1ULL << BTN_MENU_PIN) |
                           (1ULL << BTN_SPARE_PIN);
    gpio_config(&btn_cfg);

    printf("Calibrating Joystick... DON'T TOUCH ME!!!\n");
    long sum_x = 0, sum_y = 0;
    for(int i=0; i<50; i++) {
        int r_x, r_y;
        ESP_ERROR_CHECK(adc_oneshot_read(adc1_handle, JOY_X_CHAN, &r_x));
        ESP_ERROR_CHECK(adc_oneshot_read(adc1_handle, JOY_Y_CHAN, &r_y));
        sum_x += r_x; sum_y += r_y;
        vTaskDelay(10 / portTICK_PERIOD_MS);
    }
    center_x = sum_x / 50;
    center_y = sum_y / 50;
    printf("Calibration Complete.\n");
}

void drawCursorAt(int x, int y) {
    cursorSprite.pushImage(-x + 18, -y + 18, 480, 320, (uint16_t*)canvas.getBuffer());
    
    uint16_t c;
    if (is_eraser) c = TFT_BLUE; 
    else c = current_color;      
    
    int r = getBrushSize();
    if (r > 2) cursorSprite.drawCircle(18, 18, r/2 + 1, c);
    
    cursorSprite.drawFastHLine(13, 18, 11, TFT_RED);
    cursorSprite.drawFastVLine(18, 13, 11, TFT_RED);
    
    if (!is_eraser) {
        cursorSprite.fillRect(0,0, 6, 6, current_color);
        cursorSprite.fillRect(30,0, 6, 6, current_color);
        cursorSprite.fillRect(0,30, 6, 6, current_color);
        cursorSprite.fillRect(30,30, 6, 6, current_color);
    }
    cursorSprite.pushSprite(x - 18, y - 18);
}

void restoreBackgroundAt(int x, int y) {
    cursorSprite.pushImage(-x + 18, -y + 18, 480, 320, (uint16_t*)canvas.getBuffer());
    cursorSprite.pushSprite(x - 18, y - 18);
}

/* Colour selector */
void pickColourFromStick(int raw_x, int raw_y) {
    float val_x = (float)raw_x - center_x;
    float val_y = (float)raw_y - center_y;

    // Angle = Hue
    float angle = atan2(val_y, val_x) * 180.0 / M_PI;
    if (angle < 0) angle += 360.0;

    // Distance = Intensity
    float dist = sqrt(val_x*val_x + val_y*val_y);

    if (dist < 250) {
        // Center Zone: Black (Dark Mode) or White (Light Mode)
        current_color = is_light_mode ? TFT_WHITE : TFT_BLACK;
    } else {
        // Map distance to 0.0 -> 1.0 factor
        float factor = (dist - 250) / 1750.0;
        if (factor < 0.2) factor = 0.2;
        if (factor > 1.0) factor = 1.0;

        if (is_light_mode) {
            // LIGHT: Saturation changes (Fade to White)
            current_color = hsv_to_rgb565(angle, factor, 1.0);
        } else {
            // DARK: Value changes (Fade to Black)
            current_color = hsv_to_rgb565(angle, 1.0, factor);
        }
    }

    if (is_eraser) is_eraser = false;
}

extern "C" void app_main(void)
{
    if (!lcd.init()) return;
    setup_inputs();
    lcd.setRotation(1); 

    canvas.setColorDepth(16);
    canvas.setPsram(true); 
    canvas.createSprite(480, 320);
    canvas.fillScreen(bg_color);
    if (!logInit()) return;
    loadCanvas();

    settingsLoad();
    wifiStart();
    linkStart();
    
    cursorSprite.setColorDepth(16);
    cursorSprite.createSprite(36, 36);

    float cursor_x = 240.0, cursor_y = 160.0;
    int prev_x = 240, prev_y = 160;

    canvas.pushSprite(0, 0);

    /* Input States */
    int last_color_state = 1;
    int64_t color_press_start = 0;
    bool color_handled = false;

    int last_tool_state = 1;
    int64_t tool_press_start = 0;
    bool tool_handled = false;

    int last_undo_state = 1;
    int64_t undo_press_start = 0;
    bool undo_handled = false;

    int last_joy_state = 1;
    int last_menu_state = 1;

    bool was_drawing = false;

    uint32_t next_seq = 0;
    uint16_t next_stroke = 0;

    int64_t last_change = 0;
    bool unsaved = false;

    const int DEADZONE = 250;
    const float MAX_SPEED = 2;
    const float DIVISOR = 2000.0 / MAX_SPEED;

    while (1) {
        int raw_x, raw_y;
        ESP_ERROR_CHECK(adc_oneshot_read(adc1_handle, JOY_X_CHAN, &raw_x));
        ESP_ERROR_CHECK(adc_oneshot_read(adc1_handle, JOY_Y_CHAN, &raw_y));
        
        int btn_draw  = gpio_get_level((gpio_num_t)BTN_DRAW_PIN);
        int btn_undo  = gpio_get_level((gpio_num_t)BTN_UNDO_PIN);
        int btn_tool  = gpio_get_level((gpio_num_t)BTN_TOOL_PIN);
        int btn_color = gpio_get_level((gpio_num_t)BTN_COLOR_PIN);
        int btn_joy   = gpio_get_level((gpio_num_t)BTN_JOY_PIN);
        int btn_menu  = gpio_get_level((gpio_num_t)BTN_MENU_PIN);

        int64_t now = esp_timer_get_time() / 1000;

        /* Colour Button */
        if (btn_color == 0) {
            if (last_color_state == 1) {
                color_press_start = now;
                color_handled = false;
            } else {
                if (now - color_press_start > 300) {
                    // LONG HOLD -> Color Wheel
                    pickColourFromStick(raw_x, raw_y);
                    color_handled = true;
                    drawCursorAt((int)cursor_x, (int)cursor_y);
                }
            }
        } else {
            if (last_color_state == 0 && !color_handled) {
                is_light_mode = !is_light_mode;
                uint16_t old_bg = bg_color;
                bg_color = is_light_mode ? TFT_BLACK : TFT_WHITE;
                swapPalette(old_bg, bg_color);
                // Plain ink follows the paper over
                if (current_color == bg_color) current_color = old_bg;
                canvas.pushSprite(0, 0);

                StrokeEvent pe = {};
                pe.seq    = next_seq++;
                pe.dev    = settings.dev;
                pe.colour = bg_color;
                pe.flags  = EV_PALETTE;
                linkSend(pe);

                printf("Palette: %s\n", is_light_mode ? "LIGHT" : "DARK");
                drawCursorAt((int)cursor_x, (int)cursor_y);
            }
        }
        last_color_state = btn_color;

        /* Tool Button */
        if (btn_tool == 0) { 
            if (last_tool_state == 1) {
                tool_press_start = now;
                tool_handled = false;
            } else {
                if (!tool_handled && (now - tool_press_start > 500)) { 
                    is_eraser = !is_eraser; 
                    tool_handled = true;
                    drawCursorAt((int)cursor_x, (int)cursor_y);
                }
            }
        } else { 
            if (last_tool_state == 0 && !tool_handled) {
                size_index++;
                if (size_index > 2) size_index = 0;
            }
        }
        last_tool_state = btn_tool;

        /* Joystick Click */
        if (btn_joy == 0 && last_joy_state == 1) {
            is_eraser = !is_eraser;
            drawCursorAt((int)cursor_x, (int)cursor_y);
        }
        last_joy_state = btn_joy;

        /* Undo/Clear Button */
        if (btn_undo == 0) { 
            if (last_undo_state == 1) {
                undo_press_start = now;
                undo_handled = false;
            } else {
                if (!undo_handled && (now - undo_press_start > 800)) {
                    clearCanvas();
                    canvas.pushSprite(0, 0);

                    StrokeEvent ce = {};
                    ce.seq   = next_seq++;
                    ce.dev   = settings.dev;
                    ce.flags = EV_CLEAR;
                    linkSend(ce);

                    undo_handled = true;
                }
            }
        } else {
            if (last_undo_state == 0 && !undo_handled) {
                uint16_t gone = undoLastStroke(settings.dev);
                if (gone) {
                    canvas.pushSprite(0, 0);

                    StrokeEvent ue = {};
                    ue.seq    = next_seq++;
                    ue.dev    = settings.dev;
                    ue.stroke = gone;
                    ue.flags  = EV_UNDO;
                    linkSend(ue);
                }
            }
        }
        last_undo_state = btn_undo;

        /* Menu Button */
        if (btn_menu == 0 && last_menu_state == 1) {
            if (saveCanvas()) unsaved = false;
        }
        last_menu_state = btn_menu;

        if (unsaved && now - last_change > 30000) {
            if (saveCanvas()) unsaved = false;
        }

        /* Peer Strokes */
        StrokeEvent in;
        bool got_peer = false;
        int pl = 0, pt = 0, pr = 0, pb = 0;
        bool big_change = false;
        while (linkReceive(&in)) {
            applyEvent(in);

            if (in.flags & (EV_UNDO | EV_CLEAR | EV_PALETTE)) {
                big_change = true;
                got_peer = true;
                continue;
            }

            int l, t, r, b;
            eventBounds(in, l, t, r, b);
            if (!got_peer) {
                pl = l; pt = t; pr = r; pb = b;
            } else {
                if (l < pl) pl = l;
                if (t < pt) pt = t;
                if (r > pr) pr = r;
                if (b > pb) pb = b;
            }
            got_peer = true;
        }
        if (got_peer) {
            if (big_change) {
                canvas.pushSprite(0, 0);
            } else {
                // Clipped, a whole canvas push per batch would stall the loop
                lcd.setClipRect(pl, pt, pr - pl + 1, pb - pt + 1);
                canvas.pushSprite(0, 0);
                lcd.clearClipRect();
            }
            drawCursorAt(prev_x, prev_y);
            last_change = now;
            unsaved = true;
        }

        /* Cursor Movement */
        float val_x = (float)raw_x - center_x;
        float val_y = (float)raw_y - center_y;

        if (fabs(val_x) < DEADZONE) val_x = 0;
        else val_x = val_x / DIVISOR;

        if (fabs(val_y) < DEADZONE) val_y = 0;
        else val_y = val_y / DIVISOR;

        cursor_x += val_x; 
        cursor_y += val_y; 

        if (cursor_x < 18) cursor_x = 18;
        if (cursor_x > 461) cursor_x = 461;
        if (cursor_y < 18) cursor_y = 18;
        if (cursor_y > 301) cursor_y = 301;

        int curr_ix = (int)cursor_x;
        int curr_iy = (int)cursor_y;

        /* Drawing Logic */
        bool moved = (curr_ix != prev_x || curr_iy != prev_y);
        bool drawing = (btn_draw == 0);

        bool just_pressed = drawing && !was_drawing;
        if (just_pressed) next_stroke++;
        was_drawing = drawing;

        if (moved || drawing) {
            if (moved) restoreBackgroundAt(prev_x, prev_y);

            // Holding still would log the same segment over and over
            if (drawing && (moved || just_pressed)) {
                StrokeEvent e = {};
                e.seq    = next_seq++;
                e.dev    = settings.dev;
                e.stroke = next_stroke;
                e.x0 = prev_x;  e.y0 = prev_y;
                e.x1 = curr_ix; e.y1 = curr_iy;
                e.colour = is_eraser ? bg_color : current_color;
                e.size   = getBrushSize();
                e.flags  = is_eraser ? EV_ERASER : 0;
                applyEvent(e);
                linkSend(e);
                last_change = now;
                unsaved = true;
            }

            drawCursorAt(curr_ix, curr_iy);
            prev_x = curr_ix;
            prev_y = curr_iy;
        }

        vTaskDelay(1); 
    }
}
