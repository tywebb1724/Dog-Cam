#include <Arduino.h>
#include "esp_camera.h"
#include "camera_pins.h"
#include "WiFi.h"
#include "esp_http_server.h"
#include "ESP_I2S.h"

//Used to separate parts in a response
#define PART_BOUNDARY "123456789000000000000987654321"

//Variables for stream
static const char *_STREAM_CONTENT_TYPE = "multipart/x-mixed-replace;boundary=" PART_BOUNDARY;
static const char *_STREAM_BOUNDARY = "\r\n--" PART_BOUNDARY "\r\n";
static const char *_STREAM_PART = "Content-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n";
//WiFi information
const char *ssid = "Barbie";
const char *password = "Ihateicecream!";
//IP address
static IPAddress ip_address;
//Server variable
static httpd_handle_t server_video;
static httpd_handle_t server_audio;
//URI variable
static httpd_uri_t uri_path;
//Wav header variable
uint8_t wav_header[44];
//Clk pin and data pin
const int8_t I2S_CLK = 42;
const int8_t I2S_DIN = 41;
//I2S variable for audio
I2SClass I2S;

uint8_t *audio_ring_buffer;


esp_err_t audio_handler(httpd_req_t* req) {
  //Tell what type of data is coming
  if (httpd_resp_set_type(req, "audio/wav") != ESP_OK) {
    return ESP_FAIL;
  }
  //Send header
  wav_header[0] = 'R';
  wav_header[1] = 'I';
  wav_header[2] = 'F';
  wav_header[3] = 'F';
  wav_header[4] = 0xFF;
  wav_header[5] = 0xFF;
  wav_header[6] = 0xFF;
  wav_header[7] = 0x7F;
  wav_header[8] = 'W';
  wav_header[9] = 'A';
  wav_header[10] = 'V';
  wav_header[11] = 'E';
  wav_header[12] = 'f';
  wav_header[13] = 'm';
  wav_header[14] = 't';
  wav_header[15] = ' ';
  wav_header[16] = 16;
  wav_header[17] = 0;
  wav_header[18] = 0;
  wav_header[19] = 0;
  wav_header[20] = 1;
  wav_header[21] = 0;
  wav_header[22] = 1;
  wav_header[23] = 0;
  wav_header[24] = 0x80;
  wav_header[25] = 0x3E;
  wav_header[26] = 0x00;
  wav_header[27] = 0x00;
  wav_header[28] = 0x00;
  wav_header[29] = 0x7D;
  wav_header[30] = 0x00;
  wav_header[31] = 0x00;
  wav_header[32] = 2;
  wav_header[33] = 0;
  wav_header[34] = 16;
  wav_header[35] = 0;
  wav_header[36] = 'd';
  wav_header[37] = 'a';
  wav_header[38] = 't';
  wav_header[39] = 'a';
  wav_header[40] = 0xFF;
  wav_header[41] = 0xFF;
  wav_header[42] = 0xFF;
  wav_header[43] = 0x7F;

  if (httpd_resp_send_chunk(req, (const char*)wav_header, 44) != ESP_OK) {
    return ESP_FAIL;
  }
  int16_t audio_buffer[512];
  while (true) {
    //Send buffer
    for (int i = 0; i < 512; i++) {
      audio_buffer[i] = I2S.read();
    }
    if (httpd_resp_send_chunk(req, (const char*)audio_buffer, sizeof(audio_buffer)) != ESP_OK) {
      return ESP_FAIL;
    }
  }
}

//Function that handles stream chunks
esp_err_t stream_handler(httpd_req_t* req) {
  //Tell what type of data is coming
  if (httpd_resp_set_type(req, _STREAM_CONTENT_TYPE) != ESP_OK) {
    return ESP_FAIL;
  }
  while (true) {
    //Get frame buffer
    camera_fb_t *fb = esp_camera_fb_get();
    //Checks frame buffer pointer
    if (fb == NULL) {
      return ESP_FAIL;
    }
    //Send boundary
    if (httpd_resp_send_chunk(req, _STREAM_BOUNDARY, strlen(_STREAM_BOUNDARY)) != ESP_OK) {
      esp_camera_fb_return(fb);
      return ESP_FAIL;
    }
    //Send header
    char header[64];
    size_t h_len = snprintf(header, sizeof(header), _STREAM_PART, fb->len);
    if (httpd_resp_send_chunk(req, header, h_len) != ESP_OK) {
      esp_camera_fb_return(fb);
      return ESP_FAIL;
    }
    //Send buffer
    if (httpd_resp_send_chunk(req, (const char*)fb->buf, fb->len) != ESP_OK) {
      esp_camera_fb_return(fb);
      return ESP_FAIL;
    }
    //Return frame
    esp_camera_fb_return(fb);
  }
}

esp_err_t html_handler(httpd_req_t* req) {
  char html_buf[600];
  snprintf(html_buf, sizeof(html_buf), 
    "<html><body>"
    "<img src=\"/stream\"><br>"
    "<audio id=\"a\" src=\"http://%s:81/audio\"></audio>"
    "<script>"
    "document.addEventListener('click', function() {"
    "document.getElementById('a').play();"
    "}, { once: true });"
    "</script>"
    "</body></html>",
    ip_address.toString().c_str());

  //Tell what type of data is coming
  if (httpd_resp_set_type(req, "text/html") != ESP_OK) {
    return ESP_FAIL;
  }
  //Send header
  if (httpd_resp_send(req, html_buf, strlen(html_buf)) != ESP_OK) {
    return ESP_FAIL;
  }
  return ESP_OK;
}

//Initialize the wifi
void WiFi_init() {
  //Start wifi connection
  WiFi.begin(ssid, password);
  //Don't sleep in between
  WiFi.setSleep(false);
  //Wait for it to connect to wifi
  while (WiFi.status() != WL_CONNECTED) {
    delay(10);
  }
  //Get IP address
  ip_address = WiFi.localIP();
}

//Initialize the camera
bool camera_init() {
  //Define and initialize configuration variable
  camera_config_t cam_config = {};
  //Used to generate clock signal (not used in this case)
  cam_config.ledc_channel = LEDC_CHANNEL_0;
  cam_config.ledc_timer = LEDC_TIMER_0;
  //Parallel data lines to send information
  cam_config.pin_d0 = Y2_GPIO_NUM;
  cam_config.pin_d1 = Y3_GPIO_NUM;
  cam_config.pin_d2 = Y4_GPIO_NUM;
  cam_config.pin_d3 = Y5_GPIO_NUM;
  cam_config.pin_d4 = Y6_GPIO_NUM;
  cam_config.pin_d5 = Y7_GPIO_NUM;
  cam_config.pin_d6 = Y8_GPIO_NUM;
  cam_config.pin_d7 = Y9_GPIO_NUM;
  //Clock signal from ESP32 to sensor
  cam_config.pin_xclk = XCLK_GPIO_NUM;
  //Clock signal from sensor to ESP32
  cam_config.pin_pclk = PCLK_GPIO_NUM;
  //Marks when frame is starting
  cam_config.pin_vsync = VSYNC_GPIO_NUM;
  //Marks active row of pixels
  cam_config.pin_href = HREF_GPIO_NUM;
  //SCCB control bus for cam_configuring sensor
  cam_config.pin_sccb_sda = SIOD_GPIO_NUM;
  cam_config.pin_sccb_scl = SIOC_GPIO_NUM;
  //For shutting down or resetting sensor chip
  cam_config.pin_pwdn = PWDN_GPIO_NUM;
  cam_config.pin_reset = RESET_GPIO_NUM;
  //Clock frequency
  cam_config.xclk_freq_hz = 20000000; //20 MHz
  //Format of image/video
  cam_config.pixel_format = PIXFORMAT_JPEG; //JPEG format
  //Checks for PSRAM initialization
  if (psramFound()) {
    //Size of output image
    cam_config.frame_size = FRAMESIZE_QVGA;
    //Quality of resolution (lower number = higher quality)
    cam_config.jpeg_quality = 10;
    //Number of frame buffers allocated
    cam_config.fb_count = 2;
    //Mode to keep queue containing frames
    cam_config.grab_mode = CAMERA_GRAB_LATEST;
    //Places frame buffers in PSRAM
    cam_config.fb_location = CAMERA_FB_IN_PSRAM;  
  }
  //If no PSRAM detected
  else {
    //Smaller image size
    cam_config.frame_size = FRAMESIZE_VGA;
    //Lower quality
    cam_config.jpeg_quality = 12;
    //Only one frame buffer
    cam_config.fb_count = 1;
    //Mode to fill buffer when empty
    cam_config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
    //Buffer placed in DRAM
    cam_config.fb_location = CAMERA_FB_IN_DRAM;
  }
  //Initialize camera using configuration
  esp_err_t err = esp_camera_init(&cam_config);
  //If there is an error
  if (err != ESP_OK) {
    return false;
  }
  return true;
}

//Initialize uri
void uri_init() {
  uri_path.uri = "/audio";
  uri_path.method = HTTP_GET;
  uri_path.handler = &audio_handler;
  uri_path.user_ctx = NULL;
  httpd_register_uri_handler(server_audio, &uri_path);
  uri_path.uri = "/stream";
  uri_path.method = HTTP_GET;
  uri_path.handler = &stream_handler;
  uri_path.user_ctx = NULL;
  httpd_register_uri_handler(server_video, &uri_path);
  uri_path.uri = "/";
  uri_path.method = HTTP_GET;
  uri_path.handler = &html_handler;
  uri_path.user_ctx = NULL;
  httpd_register_uri_handler(server_video, &uri_path);
}

//Initialization
void setup() {
  //Set serial
  Serial.begin(115200);
  //Wait for serial
  while (!Serial) {
    delay(10);
  }

  //Initialize the wifi
  WiFi_init();
  //Create servers
  httpd_config_t video_config = HTTPD_DEFAULT_CONFIG();
  httpd_config_t audio_config = HTTPD_DEFAULT_CONFIG();
  audio_config.server_port = 81;
  audio_config.ctrl_port = 32769;
  httpd_start(&server_video, &video_config);
  httpd_start(&server_audio, &audio_config);
  //Initialize the camera
  camera_init();

  audio_ring_buffer = (uint8_t*) ps_malloc(160000);
  if (audio_ring_buffer == NULL) {
    
  }

  I2S.setPinsPdmRx(I2S_CLK, I2S_DIN);
  I2S.begin(I2S_MODE_PDM_RX, 16000, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
  //Initialize uri
  uri_init();
}

//Loop/tick function
void loop() {
  delay(50);
}
