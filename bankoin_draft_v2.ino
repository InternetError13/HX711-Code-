/*
 * BANKOIN - Smart Coin Counter and Savings Tracker
 * Fixed for 128x32 OLED displays with initialization issues
 */

#include "HX711.h"
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <EEPROM.h>

// Display configuration - Fixed for 128x32
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 32
#define OLED_RESET -1
#define SCREEN_ADDRESS 0x3C

// HX711 pins
#define LOADCELL_DOUT_PIN 2
#define LOADCELL_SCK_PIN 3

// Button pins
#define RESET_BUTTON 4
#define MENU_BUTTON 5
#define UP_BUTTON 6
#define DOWN_BUTTON 7
#define MEASURE_BUTTON 8

// Philippine coin specifications (in grams)
struct CoinSpec {
  float minWeight;
  float maxWeight;
  float value;
  const char* name;
};

CoinSpec coins[] = {
  {1.4, 2.1, 0.01, "1 Sentimo"},
  {1.9, 2.6, 0.05, "5 Sentimo"},
  {3.4, 4.1, 0.25, "25 Sentimo"},
  {4.3, 5.7, 1.00, "1 Piso"},
  {7.0, 7.8, 5.00, "5 Piso"},
  {8.3, 9.7, 10.00, "10 Piso"}
};

// EEPROM structure
struct SavedData {
  float totalSavings;
  unsigned long transactionCount;
  float lastSessionAmount;
  float dailyGoal;
  bool initialized;
};

// Global variables
HX711 scale;
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

SavedData bankData;
float calibrationFactor = -459.542;
float currentWeight = 0;
float previousWeight = 0;
unsigned long lastWeightTime = 0;
unsigned long lastButtonTime = 0;
int menuState = 0;
unsigned long lastInteraction = 0;
bool displayOn = true;

// Measurement mode control
bool measurementActive = false;
bool waitingForCoin = false;
float baselineWeight = 0;

// Button debouncing
bool resetPressed = false;
bool menuPressed = false;
bool upPressed = false;
bool downPressed = false;
bool measurePressed = false;

void setup() {
  Serial.begin(9600);
  Serial.println("BANKOIN - Smart Coin Counter Starting...");
  
  // Force I2C initialization
  Wire.begin();
  Wire.setClock(100000); // Slower I2C speed for stability
  delay(100);
  
  // Try manual display initialization approach
  Serial.println("Initializing 128x32 OLED display...");
  
  bool displayInitialized = false;
  
  // Method 1: Standard with reset
  display.clearDisplay();
  if (display.begin(SSD1306_SWITCHCAPVCC, SCREEN_ADDRESS, true, true)) {
    Serial.println("Display initialized successfully!");
    displayInitialized = true;
  } else {
    Serial.println("Standard init failed, trying alternative...");
    
    // Method 2: Manual configuration
    Wire.beginTransmission(SCREEN_ADDRESS);
    if (Wire.endTransmission() == 0) {
      Serial.println("I2C device responding, forcing initialization...");
      
      // Force the display object to think it's initialized
      display.begin(SSD1306_SWITCHCAPVCC, SCREEN_ADDRESS, false, false);
      displayInitialized = true;
    }
  }
  
  if (displayInitialized) {
    // Test display
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 0);
    display.println(F("BANKOIN STARTING..."));
    display.setCursor(0, 10);
    display.println(F("Display: 128x32"));
    display.setCursor(0, 20);
    display.println(F("Initializing..."));
    display.display();
    delay(2000);
  } else {
    Serial.println("Display initialization failed completely");
    Serial.println("Check: VCC->3.3V, SDA->A4, SCL->A5, GND->GND");
  }
  
  // Initialize load cell
  scale.begin(LOADCELL_DOUT_PIN, LOADCELL_SCK_PIN);
  Serial.println("Initializing scale...");
  
  if (scale.is_ready()) {
    Serial.println("HX711 found.");
    scale.set_scale(calibrationFactor);
    scale.tare();
    Serial.println("Scale initialized and tared.");
  } else {
    Serial.println("HX711 not found.");
    if (displayInitialized) {
      displayError("Scale Error!");
    }
    return;
  }
  
  // Initialize buttons
  pinMode(RESET_BUTTON, INPUT_PULLUP);
  pinMode(MENU_BUTTON, INPUT_PULLUP);
  pinMode(UP_BUTTON, INPUT_PULLUP);
  pinMode(DOWN_BUTTON, INPUT_PULLUP);
  pinMode(MEASURE_BUTTON, INPUT_PULLUP);
  
  // Load data from EEPROM
  loadFromEEPROM();
  
  // Initial display
  if (displayInitialized) {
    updateMainDisplay();
  }
  lastInteraction = millis();
  
  Serial.println("BANKOIN initialization complete!");
  Serial.print("Current savings: P");
  Serial.println(bankData.totalSavings, 2);
  Serial.println("System starts in MANUAL mode - press MEASURE button to add coins");
}

void loop() {
  handleButtons();
  
  // Handle measurement modes
  if (waitingForCoin && scale.is_ready()) {
    currentWeight = scale.get_units(5);
    float coinWeight = currentWeight - baselineWeight;
    
    if (coinWeight > 0.5) {
      delay(500);
      currentWeight = scale.get_units(5);
      coinWeight = currentWeight - baselineWeight;
      
      float coinValue = identifyCoin(coinWeight);
      
      if (coinValue > 0) {
        addCoin(coinValue, coinWeight);
      } else {
        displayUnknownCoin(coinWeight);
      }
      
      waitingForCoin = false;
      measurementActive = false;
      lastInteraction = millis();
      displayOn = true;
    }
  }
  
  // Auto mode weight sensing
  if (measurementActive && !waitingForCoin && scale.is_ready()) {
    currentWeight = scale.get_units(3);
    float weightChange = currentWeight - previousWeight;
    
    if (abs(weightChange) > 0.5 && millis() - lastWeightTime > 1000) {
      if (weightChange > 0.5) {
        delay(500);
        currentWeight = scale.get_units(5);
        
        float coinWeight = currentWeight - previousWeight;
        float coinValue = identifyCoin(coinWeight);
        
        if (coinValue > 0) {
          addCoin(coinValue, coinWeight);
          lastInteraction = millis();
          displayOn = true;
        } else {
          displayUnknownCoin(coinWeight);
        }
      }
      
      previousWeight = currentWeight;
      lastWeightTime = millis();
    }
  }
  
  // Auto-sleep display
  if (millis() - lastInteraction > 30000 && displayOn && !waitingForCoin) {
    display.clearDisplay();
    display.display();
    displayOn = false;
  }
  
  // Update display
  if (displayOn || waitingForCoin) {
    if (waitingForCoin) {
      displayInsertCoin();
    } else {
      switch (menuState) {
        case 0: updateMainDisplay(); break;
        case 1: updateStatsDisplay(); break;
        case 2: updateGoalsDisplay(); break;
        case 3: updateSettingsDisplay(); break;
      }
    }
  }
  
  delay(100);
}

float identifyCoin(float weight) {
  for (int i = 0; i < sizeof(coins) / sizeof(coins[0]); i++) {
    if (weight >= coins[i].minWeight && weight <= coins[i].maxWeight) {
      Serial.print("Coin identified: ");
      Serial.print(coins[i].name);
      Serial.print(" (");
      Serial.print(weight, 2);
      Serial.println("g)");
      return coins[i].value;
    }
  }
  
  Serial.print("Unknown coin weight: ");
  Serial.print(weight, 2);
  Serial.println("g");
  return 0;
}

void addCoin(float value, float weight) {
  bankData.totalSavings += value;
  bankData.transactionCount++;
  bankData.lastSessionAmount = value;
  
  saveToEEPROM();
  displayCoinAdded(value, weight);
  
  Serial.print("Coin added: P");
  Serial.print(value, 2);
  Serial.print(" | Total: P");
  Serial.println(bankData.totalSavings, 2);
}

void displayCoinAdded(float value, float weight) {
  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println(F("COIN ADDED!"));
  display.print(F("Value: P"));
  display.println(value, 2);
  display.print(F("Weight: "));
  display.print(weight, 2);
  display.println(F("g"));
  display.display();
  delay(1500);
}

void displayUnknownCoin(float weight) {
  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println(F("UNKNOWN COIN"));
  display.print(F("Weight: "));
  display.print(weight, 2);
  display.println(F("g"));
  display.display();
  delay(2000);
}

void displayInsertCoin() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(10, 0);
  display.println(F("INSERT COIN NOW"));
  display.setCursor(0, 10);
  display.println(F("Place coin gently"));
  display.setCursor(0, 20);
  display.println(F("RESET: Cancel"));
  display.display();
}

void updateMainDisplay() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(25, 0);
  display.println(F("BANKOIN"));
  
  display.setCursor(0, 10);
  display.print(F("Total: P"));
  display.println(bankData.totalSavings, 2);
  
  display.setCursor(0, 20);
  display.print(F("Coins:"));
  display.print(bankData.transactionCount);
  display.print(F(" "));
  if (measurementActive) {
    display.print(F("AUTO"));
  } else {
    display.print(F("MANUAL"));
  }
  
  display.display();
}

void updateStatsDisplay() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println(F("=== STATS ==="));
  display.print(F("Total: P"));
  display.println(bankData.totalSavings, 2);
  display.print(F("Count: "));
  display.print(bankData.transactionCount);
  
  if (bankData.transactionCount > 0) {
    float avgPerCoin = bankData.totalSavings / bankData.transactionCount;
    display.print(F(" Avg:P"));
    display.print(avgPerCoin, 2);
  }
  
  display.display();
}

void updateGoalsDisplay() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println(F("=== GOALS ==="));
  display.print(F("Goal: P"));
  display.print(bankData.dailyGoal, 2);
  
  float progress = (bankData.totalSavings / bankData.dailyGoal) * 100;
  if (progress > 100) progress = 100;
  
  display.print(F(" ("));
  display.print((int)progress);
  display.println(F("%)"));
  
  // Progress bar
  int barWidth = (int)((progress / 100.0) * 120);
  display.drawRect(0, 20, 120, 8, SSD1306_WHITE);
  display.fillRect(1, 21, barWidth, 6, SSD1306_WHITE);
  
  display.display();
}

void updateSettingsDisplay() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println(F("=== SETTINGS ==="));
  display.println(F("RESET: Calibrate"));
  display.println(F("MENU: Navigate"));
  display.display();
}

void handleButtons() {
  unsigned long currentTime = millis();
  if (currentTime - lastButtonTime < 50) return;
  
  // MEASURE button
  if (digitalRead(MEASURE_BUTTON) == LOW && !measurePressed) {
    measurePressed = true;
    lastButtonTime = currentTime;
    lastInteraction = currentTime;
    displayOn = true;
    
    if (!waitingForCoin) {
      waitingForCoin = true;
      measurementActive = false;
      
      if (scale.is_ready()) {
        baselineWeight = scale.get_units(5);
      }
      
      Serial.println("Manual measurement mode activated");
    }
  } else if (digitalRead(MEASURE_BUTTON) == HIGH) {
    measurePressed = false;
  }
  
  // RESET button
  if (digitalRead(RESET_BUTTON) == LOW && !resetPressed) {
    resetPressed = true;
    lastButtonTime = currentTime;
    lastInteraction = currentTime;
    displayOn = true;
    
    if (menuState == 3) {
      calibrateScale();
    } else if (waitingForCoin) {
      waitingForCoin = false;
      measurementActive = false;
      Serial.println("Measurement cancelled");
    } else {
      measurementActive = !measurementActive;
      if (measurementActive) {
        previousWeight = scale.get_units(3);
        Serial.println("Auto measurement enabled");
      } else {
        Serial.println("Auto measurement disabled");
      }
    }
  } else if (digitalRead(RESET_BUTTON) == HIGH) {
    resetPressed = false;
  }
  
  // MENU button
  if (digitalRead(MENU_BUTTON) == LOW && !menuPressed) {
    menuPressed = true;
    lastButtonTime = currentTime;
    lastInteraction = currentTime;
    displayOn = true;
    
    if (waitingForCoin) {
      waitingForCoin = false;
      measurementActive = false;
    }
    
    menuState = (menuState + 1) % 4;
    Serial.print("Menu state: ");
    Serial.println(menuState);
  } else if (digitalRead(MENU_BUTTON) == HIGH) {
    menuPressed = false;
  }
  
  // UP button
  if (digitalRead(UP_BUTTON) == LOW && !upPressed) {
    upPressed = true;
    lastButtonTime = currentTime;
    lastInteraction = currentTime;
    displayOn = true;
    
    if (menuState == 2) {
      bankData.dailyGoal += 5.0;
      if (bankData.dailyGoal > 1000.0) bankData.dailyGoal = 1000.0;
      saveToEEPROM();
    }
  } else if (digitalRead(UP_BUTTON) == HIGH) {
    upPressed = false;
  }
  
  // DOWN button
  if (digitalRead(DOWN_BUTTON) == LOW && !downPressed) {
    downPressed = true;
    lastButtonTime = currentTime;
    lastInteraction = currentTime;
    displayOn = true;
    
    if (menuState == 2) {
      bankData.dailyGoal -= 5.0;
      if (bankData.dailyGoal < 5.0) bankData.dailyGoal = 5.0;
      saveToEEPROM();
    }
  } else if (digitalRead(DOWN_BUTTON) == HIGH) {
    downPressed = false;
  }
}

void calibrateScale() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println(F("CALIBRATION"));
  display.println(F("Remove all items"));
  display.println(F("Press UP to tare"));
  display.display();
  
  while (digitalRead(UP_BUTTON) == HIGH) {
    delay(50);
  }
  
  scale.tare();
  
  display.clearDisplay();
  display.setCursor(0, 0);
  display.println(F("Place 1 Piso coin"));
  display.println(F("Press UP when ready"));
  display.display();
  
  while (digitalRead(UP_BUTTON) == HIGH) {
    delay(50);
  }
  
  float reading = scale.get_units(10);
  calibrationFactor = reading / 5.0;
  scale.set_scale(calibrationFactor);
  
  display.clearDisplay();
  display.setCursor(0, 0);
  display.println(F("Calibrated!"));
  display.print(F("Factor: "));
  display.println(calibrationFactor, 2);
  display.display();
  delay(2000);
  
  Serial.print("New calibration factor: ");
  Serial.println(calibrationFactor, 6);
}

void saveToEEPROM() {
  bankData.initialized = true;
  EEPROM.put(0, bankData);
}

void loadFromEEPROM() {
  EEPROM.get(0, bankData);
  
  if (!bankData.initialized) {
    bankData.totalSavings = 0.0;
    bankData.transactionCount = 0;
    bankData.lastSessionAmount = 0.0;
    bankData.dailyGoal = 50.0;
    bankData.initialized = true;
    saveToEEPROM();
    Serial.println("EEPROM initialized with default values");
  } else {
    Serial.println("Data loaded from EEPROM");
  }
}

void displayError(const char* error) {
  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println(F("ERROR"));
  display.setCursor(0, 10);
  display.println(error);
  display.display();
}