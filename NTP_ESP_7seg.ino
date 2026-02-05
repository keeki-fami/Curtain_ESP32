#define ENABLE_USER_AUTH
#define ENABLE_DATABASE
#define CURTAIN_OPEN 0
#define CURTAIN_CLOSE 1
#include <WiFi.h>
#include <time.h>
#include <String.h>
#include <FirebaseClient.h>
#include <WiFiClientSecure.h>
#include "secret_info.h"
#include <ArduinoJson.h>

// 現在時刻の管理
struct current_time {
  int minute;       // 現在時刻(分)
  int hour;         // 現在時刻(時)
  int weekday_idx;  // 現在時刻(曜日のインデックス)
};

// 直近のタイマー開閉時刻の管理
struct next_time {
  int minute;       // 次の開閉時刻(分)
  int hour;         // 次の開閉時刻(時)
  int weekday_idx;  // 次の開閉時刻(曜日のインデックス)
};

// 現在のカーテンの開閉状況
struct curtain_status {
  int openclose;      // 現在の開閉状況
  int old_openclose;  // 一つ前の開閉状況(loopにおける)
};

struct current_time current_object = { 0, 0, 0 };
struct next_time next_object = { 0, 0, 0 };
struct curtain_status openclose_object = { 0, 0 };

bool isAlerted = false;
bool isRequest = false;
// int openclose = CURTAIN_OPEN;
// int old_openclose = CURTAIN_OPEN;
String next_TimerData = "00:00";
String next_TimerWeekday = "sunday";

String weekday_set[] = {
  "sunday",
  "monday",
  "tuesday",
  "wednesday",
  "thursday",
  "friday",
  "saturday"
};

StaticJsonDocument<512> doc;
StaticJsonDocument<512> jsondata_forset;
String serialized_jsondata_forset;

// ユーザ定義の関数のプロトタイプ宣言
void processData(AsyncResult &aResult);
void processData2(AsyncResult &aResult);

bool onetimeTest = false;

// esp32をネットワークにつなげるためのssid & pass
const char *ssid = SSID;
const char *password = PASSWORD;

// configuration for fetch time from ntp server
const char *timeZone = "JST-9";       //日本時間
const char *server = "pool.ntp.org";  //NTPサーバ

// 3:FirebaseAuthenticationの認証用オブジェクト
UserAuth user_auth(API_KEY, USER_EMAIL, USER_PASS);

bool taskConpleted = false;

// Use SSL client for sync and async tasks for demonstation only
WiFiClientSecure ssl_client;
WiFiClientSecure ssl_client2;
using AsyncClient = AsyncClientClass;
AsyncClient async_client(ssl_client), async_client2(ssl_client2);

// 認証用ハンドラクラス
FirebaseApp app;

// realtimedatabaseのサービスを提供するクラス
RealtimeDatabase Database;

unsigned long lastSyncMillis = 0;
time_t baseTime = 0;  //NTPで取得したUNIX時間

AsyncResult dbResult;

void setup() {
  pinMode(OpenCurtain, OUTPUT);
  pinMode(CloseCurtain, OUTPUT);
  Serial.begin(115200);
  delay(1000);

  //ESP32を、クライアント(NTP取得,firebase)とする。
  WiFi.mode(WIFI_MODE_STA);

  // 接続を要求
  WiFi.begin(ssid, password);
  delay(1000);
  Serial.println("サーバとして起動");

  delay(1000);

  int count = 0;  // 接続時のカウントアップ用変数
  // Wi-Fiの接続確認用
  while (WiFi.status() != WL_CONNECTED) {
    delay(1000);
    Serial.print(".");
    count++;
    if (count > 30) {
      Serial.println("x");
      Serial.println("Wi-Fi接続に失敗しました。");
      Serial.println("再接続します。");
      count = 0;
    }
  }

  // Wi-Fi接続成功した時の出力
  Serial.println("o");
  Serial.println("接続に成功しました。");

  // skip sertificate verification(証明書の確認のスキップ)
  ssl_client.setInsecure();

  // NTPから時刻取得、RTCの設定
  configTzTime(timeZone, server);

  struct tm localTime;
  if (getLocalTime(&localTime)) {
    Serial.println("NTPから時刻を取得しました。");
    baseTime = mktime(&localTime);
    lastSyncMillis = millis();
  } else {
    Serial.println("NTPから時刻の取得に失敗しました。");
  }
  initializeApp(async_client, app, getAuth(user_auth));
  // initializeApp(async_client2, app, getAuth(user_auth));

  // bind the firebaseapp with my firebase cloud services class
  app.getApp<RealtimeDatabase>(Database);

  // set the realtime database url
  Database.url(FIREBASE_URL);
}

int Button_flag = 1;  //0:true 1:false
int manager = 1;

// カーテンを開けるときに呼ぶ。
void motorOpenCurtain() {
  Serial.println("カーテン開けてます。。。");
  digitalWrite(OpenCurtain, HIGH);
  delay(3000);
  digitalWrite(OpenCurtain, LOW);
}

// カーテンを閉めるときに呼ぶ。
void motorCloseCurtain() {
  Serial.println("カーテン閉じてます。。。");
  digitalWrite(CloseCurtain, HIGH);
  delay(3000);
  digitalWrite(CloseCurtain, LOW);
}

// get,setメソッドの実行回数を、制限する。
int firebase_base = 0;
void loop() {

  static unsigned long previous = 0;

  firebase_base += 1;
  app.loop();

  // 認証状態を維持できているかの確認
  if (firebase_base >= 30000) {
    firebase_base = 0;
    if (app.ready() && !isRequest) {
      onetimeTest = true;
      Serial.println("送信します。");
      // Async call with callback function
      Database.get(
        async_client,
        "",
        processData,
        false,
        "RealtimeDatabase_GetTask");

      Database.set<String>(
        async_client,
        "/next_TimerData/next_time",
        next_TimerData,
        processData2,
        "RealtimeDatabase_SetTask");

      Database.set<String>(
        async_client,
        "/next_TimerData/next_weekday",
        next_TimerWeekday,
        processData2,
        "RealtimeDatabase_SetTask");
    }
    if (app.ready() && isRequest) {
      Serial.println("setをする");
      Database.set<String>(
        async_client,
        "/OpenClose/openclose",
        "0",
        processData2,
        "RealtimeDatabase_SetTask");
      isRequest = false;
    }
  }

  // 時刻の取得、更新
  // ==============================

  // 時刻の取得と更新（10000msごとに）
  if (millis() - previous > 20000) {
    struct tm localTime;
    if (getLocalTime(&localTime)) {
      current_object.hour = localTime.tm_hour;
      current_object.minute = localTime.tm_min;
      current_object.weekday_idx = localTime.tm_wday;
      Serial.printf("%02d:%02d\n", current_object.hour, current_object.minute);
      Serial.print("現在の時刻");
      Serial.print(":");
      Serial.print(current_object.hour);
      Serial.print(":");
      Serial.println(current_object.minute);
      Serial.print("現在の曜日:");
      Serial.println(current_object.weekday_idx);
      Serial.print("次の曜日");
      Serial.println(next_object.weekday_idx);
    } else {
      Serial.println("時刻の取得に失敗しました。");
    }
    previous = millis();
  }

  unsigned long elapsedMillis = millis() - lastSyncMillis;
  time_t currentTime = baseTime + elapsedMillis / 1000;

  if ((current_object.hour == next_object.hour) && (current_object.minute == next_object.minute) && !isAlerted) {
    motorOpenCurtain();
    isRequest = true;
    isAlerted = true;
  }

  if (openclose_object.openclose != openclose_object.old_openclose) {
    if (openclose_object.openclose == 0) {
      motorOpenCurtain();
    } else {
      motorCloseCurtain();
    }
  }
  openclose_object.old_openclose = openclose_object.openclose;
}

void determine_time() {
  int today_idx = current_object.weekday_idx;
  int tomorrow_idx = (today_idx + 1) % 7;
  int next_TimerWeekdayIdx = current_object.weekday_idx;


  String today = doc["TimerData"][weekday_set[today_idx]];
  Serial.print("現在の曜日の設定時間：");
  Serial.println(today);

  Serial.print("現在の時刻");
  Serial.print(":");
  Serial.print(current_object.hour);
  Serial.print(":");
  Serial.println(current_object.minute);


  // 文字の解析
  int temp_hour = today.substring(0, 2).toInt();
  int temp_minute = today.substring(3, 5).toInt();

  if (current_object.hour < temp_hour) {
    // TODO:use today
    if (next_object.hour != temp_hour) { isAlerted = false; }
    next_object.hour = temp_hour;
    next_object.minute = temp_minute;
  } else if (current_object.hour == temp_hour) {
    if (current_object.minute < temp_minute) {
      // TODO: use today
      if (next_object.hour != temp_hour) { isAlerted = false; }
      next_object.hour = temp_hour;
      next_object.minute = temp_minute;
    } else {
      // TODO: use tomorrow
      Serial.println("明日のタイマーを使用します。");
      String tomorrow = doc["TimerData"][weekday_set[tomorrow_idx]];
      temp_hour = tomorrow.substring(0, 2).toInt();
      temp_minute = tomorrow.substring(3, 5).toInt();
      if (next_object.hour != temp_hour) { isAlerted = false; }
      next_object.hour = temp_hour;
      next_object.minute = temp_minute;
      next_TimerWeekdayIdx = (next_TimerWeekdayIdx + 1) % 7;
    }
  } else {
    // TODO : use tomorrow
    String tomorrow = doc["TimerData"][weekday_set[tomorrow_idx]];
    temp_hour = tomorrow.substring(0, 2).toInt();
    temp_minute = tomorrow.substring(3, 5).toInt();
    if (next_object.hour != temp_hour) { isAlerted = false; }
    next_object.hour = temp_hour;
    next_object.minute = temp_minute;
    next_TimerWeekdayIdx = (next_TimerWeekdayIdx + 1) % 7;
  }

  String temp1 = String(next_object.hour);
  String temp2 = String(next_object.minute);

  if (temp1.length() == 1) {
    temp1 = "0" + temp1;
  }
  if (temp2.length() == 1) {
    temp2 = "0" + temp2;
  }
  next_TimerData = temp1 + ":" + temp2;
  next_TimerWeekday = weekday_set[next_TimerWeekdayIdx];
  next_object.weekday_idx = next_TimerWeekdayIdx;
}

void update_openclose() {
  openclose_object.openclose = doc["OpenClose"]["openclose"].as<int>();
  Serial.print("opencloseの値");
  Serial.println(openclose_object.openclose);
}

void processData2(AsyncResult &aResult) {
  if (!aResult.isResult())
    return;
  if (aResult.isError()) {
    Firebase.printf("cant get task: %s, msg: %s, code: %d\n", aResult.uid().c_str(), aResult.error().message().c_str(), aResult.error().code());
  }
  if (aResult.available())
    Firebase.printf("task: %s, payload: %s\n", aResult.uid().c_str(), aResult.c_str());
}

void processData(AsyncResult &aResult) {
  // Exits when no result is available when calling from the loop.
  if (!aResult.isResult())
    return;

  if (aResult.available()) {
    Firebase.printf("task: %s, payload: %s\n", aResult.uid().c_str(), aResult.c_str());
    DeserializationError error = deserializeJson(doc, aResult.c_str());

    if (error) {
      Serial.print("Json失敗");
      Serial.println(error.c_str());
      return;
    }

    // 次のタイマーの時間をセットする。
    determine_time();
    update_openclose();
    serializeJson(doc, Serial);
    Serial.println("");
    Serial.print("次にならす時間（timer_hour）:");
    Serial.println(next_object.hour);
    Serial.print("次に鳴らす時間（timer_minute）:");
    Serial.println(next_object.minute);
    Serial.print("next_TimerData : ");
    Serial.println(next_TimerData);
  }

  if (aResult.isError()) {
    Firebase.printf("Error task: %s, msg: %s, code: %d\n", aResult.uid().c_str(), aResult.error().message().c_str(), aResult.error().code());
  }
}