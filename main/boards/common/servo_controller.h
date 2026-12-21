
#ifndef __SERVO_CONTROLLER_H__
#define __SERVO_CONTROLLER_H__

#include <algorithm>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_log.h"
#include "mcp_server.h"

class ServoController {
private:
    static constexpr gpio_num_t SERVO_GPIO = GPIO_NUM_17;

    static constexpr ledc_mode_t LEDC_MODE = LEDC_LOW_SPEED_MODE;
    static constexpr ledc_timer_t LEDC_TIMER = LEDC_TIMER_2;
    static constexpr ledc_channel_t LEDC_CHANNEL = LEDC_CHANNEL_1;

    static constexpr uint32_t PWM_FREQUENCY = 50;
    //static constexpr uint32_t PWM_RESOLUTION = LEDC_TIMER_14_BIT;
    static constexpr ledc_timer_bit_t PWM_RESOLUTION = LEDC_TIMER_14_BIT;

    static constexpr int MIN_PULSE_US = 1000;
    static constexpr int MAX_PULSE_US = 2000;
    static constexpr int PWM_PERIOD_US = 20000;

    int current_angle_ = 90;

    void SetAngle(int angle) {
        // Giới hạn góc trong khoảng 0-180
        angle = std::clamp(angle, 0, 180);

        // Chuyển góc thành độ rộng xung
        int pulse_us = MIN_PULSE_US +
            (MAX_PULSE_US - MIN_PULSE_US) * angle / 180;

        // Chuyển độ rộng xung thành duty
        uint32_t max_duty = (1U << 14) - 1;

        uint32_t duty = pulse_us * max_duty / PWM_PERIOD_US;

        ESP_ERROR_CHECK(
            ledc_set_duty(LEDC_MODE, LEDC_CHANNEL, duty)
        );

        ESP_ERROR_CHECK(
            ledc_update_duty(LEDC_MODE, LEDC_CHANNEL)
        );

        current_angle_ = angle;

        ESP_LOGI("Servo", "Angle: %d, pulse: %d us, duty: %lu",
                 angle, pulse_us, (unsigned long)duty);
    }

public:
    ServoController() {
        // 1. Cấu hình LEDC Timer
        ledc_timer_config_t timer_config = {};

        timer_config.speed_mode = LEDC_MODE;
        //timer_config.duty_resolution =            static_cast<ledc_timer_bit_t>(PWM_RESOLUTION);
        timer_config.duty_resolution = PWM_RESOLUTION; 
        timer_config.timer_num = LEDC_TIMER;
        timer_config.freq_hz = PWM_FREQUENCY;
        timer_config.clk_cfg = LEDC_AUTO_CLK;

        ESP_ERROR_CHECK(ledc_timer_config(&timer_config));

        // 2. Cấu hình LEDC Channel và GPIO
        ledc_channel_config_t channel_config = {};

        channel_config.gpio_num = SERVO_GPIO;
        channel_config.speed_mode = LEDC_MODE;
        channel_config.channel = LEDC_CHANNEL;
        channel_config.intr_type = LEDC_INTR_DISABLE;
        channel_config.timer_sel = LEDC_TIMER;
        channel_config.duty = 0;
        channel_config.hpoint = 0;

        ESP_ERROR_CHECK(ledc_channel_config(&channel_config));

        // 3. Đăng ký MCP Tool
        auto& mcp_server = McpServer::GetInstance();

        mcp_server.AddTool(
            "self.servo.set_angle",
            "Set servo angle between 0 and 180 degrees",
            PropertyList({
                Property("angle", kPropertyTypeInteger, 0, 180)
            }),
            [this](const PropertyList& properties) -> ReturnValue {
                int angle = properties["angle"].value<int>();

                SetAngle(angle);

                return true;
            }
        );

        // Đưa servo về giữa khi khởi tạo
        SetAngle(90);
    }
};

#endif
