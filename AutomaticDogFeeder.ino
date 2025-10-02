#include <NTPClient.h>
#include <ESP8266WiFi.h>
#include <WiFiUdp.h>
#include <Timezone.h>   // https://github.com/JChristensen/Timezone

#ifndef STASSID
#define STASSID "Tello_Net"
#define STAPSK  "******" // Fill out
#endif

const char* ssid     = STASSID;
const char* password = STAPSK;

const int HowiePin = 16; // D0
const int SophiePin = 4; // D1
const int MileyPin = 5;  // D2
const int WifiStatusPin = 2;  // D2

const long utcOffsetInSecondsDaylightSavings = -4 * 60 * 60; // EST Daylight savings is UTC -4
const long utcOffsetInSeconds = -5 * 60 * 60; // EST is UTC -5
const int feedHours[] = {9, 19}; // feeding times 9am / 7pm

char daysOfTheWeek[7][12] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
unsigned long timeBetweenFeeding = 0;
unsigned long previousFeedTime = 0;
int nextFeedHourIndex = 0;

// Define NTP Client to get time
WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP, "pool.ntp.org", utcOffsetInSeconds);

// Create a Timezone object for Eastern Time (EST)
TimeChangeRule usEDT = {"EDT", Second, Sun, Mar, 2, -240};  //UTC - 4 hours
TimeChangeRule usEST = {"EST", First, Sun, Nov, 2, -300};   //UTC - 5 hours
Timezone usEastern(usEDT, usEST);

void setup() {
  Serial.begin(115200);

  pinMode(HowiePin, OUTPUT);
  pinMode(SophiePin, OUTPUT);
  pinMode(MileyPin, OUTPUT);
  pinMode(WifiStatusPin, OUTPUT);

  // Relays are low triggered
  digitalWrite(HowiePin, HIGH);
  digitalWrite(MileyPin, HIGH);
  digitalWrite(SophiePin, HIGH);
  digitalWrite(WifiStatusPin, LOW);
  
  // We start by connecting to a WiFi network
  Serial.println();
  Serial.println();
  Serial.print("Connecting to ");
  Serial.println(ssid);

  /* Explicitly set the ESP8266 to be a WiFi-client, otherwise, it by default,
     would try to act as both a client and an access-point and could cause
     network-issues with your other WiFi-devices on your WiFi-network. */
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);

  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  digitalWrite(WifiStatusPin, HIGH);

  Serial.println();
  Serial.println("WiFi connected");
  Serial.println("IP address: ");
  Serial.println(WiFi.localIP());
  Serial.println();

  Serial.println();
  Serial.println("Found " + String(feedTimeSize()) + " feeding times");  
  for (byte i = 0; i < feedTimeSize(); i = i + 1) {      
    nextFeedHourIndex = i;
    int feedTime = feedHours[i];
    Serial.println("  Time " + String(i) + " feed hour is: " + String(feedTime));
  }
  Serial.println();
  timeClient.begin();
  timeClient.update();
  WifiCheck(); 
  UpdatePreviousFeedTime();
}

void loop() {
  Production();
}

void Production() {
  ManageFeedingDogs(); 
  WifiCheck(); 
}

void WifiCheck() {
  if (WiFi.status() == WL_CONNECTED) {
    // Long blink shows we are still connected
    UpdateTimeClient();
    // Serial.println(TimeLong());
    digitalWrite(WifiStatusPin, LOW);
    delay(2000);
    digitalWrite(WifiStatusPin, HIGH);
    delay(2000);
  }
  else {    
    // Blink 10 times quickly showing we aren't connected
    for (int i = 0; i < 10; i++) {      
      digitalWrite(WifiStatusPin, LOW);
      delay(200);
      digitalWrite(WifiStatusPin, HIGH);      
      delay(200);
    }
    ReconnectWifi();
  }
}

void UpdateTimeClient() {
  // Get current time
  time_t utc = usEastern.toLocal(timeClient.getEpochTime());
  // Check if it's daylight saving time
  if (usEastern.locIsDST(utc)) {
    timeClient.setTimeOffset(utcOffsetInSecondsDaylightSavings);
  } else {
    timeClient.setTimeOffset(utcOffsetInSeconds);
  }    
  timeClient.update();
}

void SetNextFeedHourIndex() {
  if (WiFi.status() == WL_CONNECTED) {
    int hour = timeClient.getHours(); 
    for (byte i = 0; i < feedTimeSize(); i = i + 1) {      
      nextFeedHourIndex = i;
      int feedTime = feedHours[i];
      if (hour < feedTime) {
        Serial.println("Current hour is " + String(hour) + ". Setting next feed hour to: " + String(feedTime)); 
        return;
      }
      Serial.println("Current hour " + String(hour) + " is not less than feed hour index " + String(i) + ": " + String(feedTime)); 
    }

    // If we are past the last feed hour, then the next feed hour is the first one
    Serial.println("Current hour is " + String(hour) + ". Setting next feed hour to: " + String(feedHours[0])); 
    nextFeedHourIndex = 0;
  }
}

int feedTimeSize() {
  return sizeof(feedHours) / sizeof(feedHours[0]);
}

void IterateNextFeedHourIndex() {
  nextFeedHourIndex = NextPossibleFeedHourIndex();
}

int NextPossibleFeedHourIndex() {
  int nextPossibleFeedHourIndex = nextFeedHourIndex + 1;
  if (nextPossibleFeedHourIndex >= feedTimeSize()) {
    nextPossibleFeedHourIndex = 0;
  }
  return nextPossibleFeedHourIndex;
}

void UpdatePreviousFeedTime() {
  previousFeedTime = millis();
  if (WiFi.status() == WL_CONNECTED) {
    SetNextFeedHourIndex();
    int nextFeedHour = feedHours[nextFeedHourIndex];
    int hours = timeClient.getHours();            
    int mins = timeClient.getMinutes();    
    int secs = timeClient.getSeconds();

    Serial.println("Expected next feed hour is " + String(nextFeedHour) + ". Currently it is: " + TimeLong());
    
    int minsPastHourInMillis = mins * 60 * 1000;
    int secsPastHourInMillis = secs * 1000;
    
    timeBetweenFeeding = 1000 * 60 * 60 * getHoursUntilNextFeeding(hours, nextFeedHour) - minsPastHourInMillis - secsPastHourInMillis;
  }
  else {
    // We aren't connected to wifi so we need to set the time to the next feeding
    // with calculations based on the feeding times. We can assume that we were close 
    // to the last feed hour so we just need to set the interval between the next feeding
    // time and now.   
    timeBetweenFeeding = 1000 * 60 * 60 * getHoursUntilNextFeeding(feedHours[nextFeedHourIndex], feedHours[NextPossibleFeedHourIndex()]);
    IterateNextFeedHourIndex(); // We will manually interate the next feeding hour index since we don't have wifi time to base it off of
  }
  int nextFeedHour = feedHours[nextFeedHourIndex];
  unsigned long timeBetweenFeedingSeconds = timeBetweenFeeding / 1000;
  unsigned long timeBetweenFeedingMinutes = timeBetweenFeedingSeconds / 60;
  unsigned long timeBetweenFeedingHours = timeBetweenFeedingMinutes / 60;
  Serial.println("Next feed hour is " + String(nextFeedHour) + ". There is " + String(timeBetweenFeeding) + "ms between that time and now");
  Serial.println("  " + String(timeBetweenFeedingHours) + " hours");
  Serial.println("  " + String(timeBetweenFeedingMinutes) + " mins");
  Serial.println("  " + String(timeBetweenFeedingSeconds) + " seconds");
}

int getHoursUntilNextFeeding(int currentFeedHour, int nextFeedHour) {
  if (nextFeedHour < currentFeedHour) {
    // The next feed hour is the next day so add 24 to determine the actual interval
    Serial.println("Next feeding hour is " + String(nextFeedHour) + " which is tomorrow.");
    nextFeedHour = nextFeedHour + 24;
  }
  int hoursUntilNextFeed = nextFeedHour - currentFeedHour;
  Serial.println("Hours between next feeding is: " + String(hoursUntilNextFeed));
  return hoursUntilNextFeed;
}

bool ShouldFeedDogs() {
  if (millis() - previousFeedTime >= timeBetweenFeeding) {
    return true;
  }
  return false;
}

void ManageFeedingDogs() {
  if (ShouldFeedDogs()) {
      UpdatePreviousFeedTime();
      FeedDogs();
  }
}

String TimeLong() {
  return String(daysOfTheWeek[timeClient.getDay()]) + ", " + timeClient.getFormattedTime();
}

void ReconnectWifi() {
  int connectionAttempts = 0;
  while (WiFi.status() != WL_CONNECTED && connectionAttempts < 5) {
    Serial.println("Reconnecting to WiFi... Attempt " + String(connectionAttempts));
    WiFi.disconnect();
    WiFi.reconnect();
    Serial.println("Waiting 10 seconds to check status...");
    delay(10000);
    connectionAttempts++;
  }
}

void Test() {
  FeedDogs();
  delay(1000 * 3000000);
}

void TestFeedDogs() {
  digitalWrite(HowiePin, LOW);  // 2550
  delay(1750); // sophie 3500 howie and miley 1750
  digitalWrite(HowiePin, HIGH);
}

void FeedDogs() {
  // Motors turn at 15 RPM (rotations per minute)
  // 4 seconds = 1 full rotation
  Serial.println("Feeding the dogs!...");
  
  // Relays are low triggered
  // Motors can not start all at once due to voltage spike
  digitalWrite(SophiePin, LOW);  
  delay(400);
  digitalWrite(MileyPin, LOW);
  delay(400);
  digitalWrite(HowiePin, LOW);

  delay(1350);
  digitalWrite(MileyPin, HIGH);
  delay(400);
  digitalWrite(HowiePin, HIGH);
  delay(950);
  digitalWrite(SophiePin, HIGH);
  
}
