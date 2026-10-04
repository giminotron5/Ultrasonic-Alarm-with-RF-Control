/*
 * ============================================================
 *  RF ULTRASONIC ALARM SYSTEM
 * ============================================================
 *
 *  MCU:
 *      Arduino UNO
 *
 *  RF Receiver:
 *      ASK DX-RF 433MHz
 *
 *  RF Library:
 *      RCSwitch
 *
 *  Ultrasonic:
 *      SRF05
 *
 *  Features:
 *      - Active / Deactive by RF remote
 *      - Motion detection by changes in ultrasonic distance
 *      - Alarm mute by RF remote
 *      - 3-button RF remote
 *      - Remote learning
 *      - EEPROM storage
 *      - Learning button long press
 *      - Buzzer feedback
 *
 * ============================================================
 */

#include <Arduino.h>
#include <RCSwitch.h>

/*************************************************************/
/*  FEATURE_CONFIG                                           */
/*************************************************************/
#pragma region FEATURE_CONFIG {

#define ENABLE_LEARNING 0

#if ENABLE_LEARNING
  #include <EEPROM.h>
  #define ENABLE_EEPROM 1
#endif

#pragma endregion }

/*************************************************************/
/*  PIN MAP                                                  */
/*************************************************************/
#pragma region PIN_MAP {

#define RF_RECEIVER_PIN  2
#define SRF05_ECHO_PIN   6
#define SRF05_TRIG_PIN   7
#define BUZZER_PIN       9
#define SIREN_PIN        10
#define LEARN_BUTTON_PIN 8

#if !ENABLE_LEARNING
  #undef LEARN_BUTTON_PIN
#endif

#pragma endregion }

/*************************************************************/
/*  PROJECT CONFIGURATION                                    */
/*************************************************************/
#pragma region PROJECT_CONFIG {

#define BUTTON1_VALUE 9798305UL
#define BUTTON2_VALUE 9798312UL
#define BUTTON3_VALUE 9798306UL

#define SIREN_ACTIVE_LOW           true
#define SYSTEM_DEFAULT_ACTIVE      true
#define MOTION_THRESHOLD_CM        8
#define MOTION_CONFIRMATION_COUNT  2
#define MOTION_CONFIRMATION_WINDOW 3

#define SIREN_MUTE_DURATION_MS 20000UL
#define ULTRASONIC_INTERVAL_MS 30
#define ULTRASONIC_TIMEOUT_US  25000UL
#define RF_DEBOUNCE_MS         400
#define LEARN_CODE_QUIET_MS    350UL

#if ENABLE_LEARNING
  #define LEARN_HOLD_TIME_MS    10000UL
  #define LEARN_CODE_TIMEOUT_MS 30000UL
#endif

#if ENABLE_EEPROM
  #undef BUTTON1_VALUE
  #undef BUTTON2_VALUE
  #undef BUTTON3_VALUE

  #define EEPROM_MAGIC          0xA5
  #define EEPROM_ADDRESS_MAGIC  0
  #define EEPROM_ADDRESS_REMOTE 4
#endif

#pragma endregion }

/*************************************************************/
/*  TYPES                                                    */
/*************************************************************/
#pragma region TYPES {

enum RemoteButton
{
  REMOTE_BUTTON_1 = 0,
  REMOTE_BUTTON_2,
  REMOTE_BUTTON_3,

  REMOTE_BUTTON_COUNT
};

enum SystemState
{
  SYSTEM_DEACTIVE = 0,
  SYSTEM_ACTIVE
};
enum AlarmState
{
  ALARM_IDLE = 0,
  ALARM_ACTIVE,
  ALARM_MUTED
};

enum BuzzerPattern
{
  BUZZER_PATTERN_NONE = 0,
  BUZZER_PATTERN_LEARNING_START,
  BUZZER_PATTERN_SUCCESS,
  BUZZER_PATTERN_ERROR,
  BUZZER_PATTERN_WAITING
};

struct RemoteCode
{
  unsigned long value;
  bool          valid;
};

#pragma endregion }

/*************************************************************/
/*  GLOBAL VARIABLES & OBJECTS                               */
/*************************************************************/
#pragma region GLOBALS {

RCSwitch    rfReceiver = RCSwitch();
RemoteCode  remoteCodes[REMOTE_BUTTON_COUNT];
SystemState systemState = SYSTEM_DEACTIVE;
AlarmState  alarmState  = ALARM_IDLE;

unsigned long lastUltrasonicRead = 0;
unsigned long lastRfCommandTime  = 0;
unsigned long sirenMuteTimer     = 0;

uint8_t  motionCalibrationSamples                   = 0;
uint8_t  motionCalibrationCount                     = 0;
uint16_t motionCalibrationTotal                     = 0;
uint16_t motionBaselineCM                           = 0;
bool     motionBaselineValid                        = false;
bool     motionBaselineNoEcho                       = false;
bool     motionEvidence[MOTION_CONFIRMATION_WINDOW] = {};
uint8_t  motionEvidenceIndex                        = 0;
uint8_t  motionEvidenceCount                        = 0;

BuzzerPattern currentBuzzerPattern = BUZZER_PATTERN_NONE;
uint8_t       buzzerStep           = 0;
unsigned long buzzerStepStarted    = 0;

#if ENABLE_LEARNING
RemoteCode    learningCandidateCode;
bool          learningCandidatePending  = false;
unsigned long learningCandidateLastSeen = 0;
#endif

#pragma endregion }

/*************************************************************/
/*  BUZZER                                                   */
/*************************************************************/
#pragma region BUZZER {

void buzzerOff() { digitalWrite(BUZZER_PIN, LOW); }

void startBuzzerPattern(BuzzerPattern pattern)
{
  currentBuzzerPattern = pattern;
  buzzerStep           = 0;
  buzzerStepStarted    = millis();
  digitalWrite(BUZZER_PIN, HIGH);
}

bool getBuzzerStep(uint8_t step, uint16_t &durationMs)
{
  switch(currentBuzzerPattern)
  {
    case BUZZER_PATTERN_LEARNING_START:
      if(step >= 5) { return false; }
      durationMs = (step == 4) ? 300 : ((step % 2 == 0) ? 100 : 80);
      return true;

    case BUZZER_PATTERN_SUCCESS:
      if(step >= 7) { return false; }
      durationMs = (step == 6) ? 400 : ((step % 2 == 0) ? 100 : 80);
      return true;

    case BUZZER_PATTERN_ERROR:
      if(step >= 3) { return false; }
      durationMs = (step == 1) ? 100 : 500;
      return true;

    case BUZZER_PATTERN_WAITING:
      if(step >= 1) { return false; }
      durationMs = 80;
      return true;

    case BUZZER_PATTERN_NONE:
    default:
      return false;
  }
}

void processBuzzer()
{
  if(currentBuzzerPattern == BUZZER_PATTERN_NONE) { return; }

  unsigned long now = millis();
  uint16_t      durationMs;
  while(getBuzzerStep(buzzerStep, durationMs) && now - buzzerStepStarted >= durationMs)
  {
    buzzerStepStarted += durationMs;
    buzzerStep++;

    if(!getBuzzerStep(buzzerStep, durationMs))
    {
      currentBuzzerPattern = BUZZER_PATTERN_NONE;
      buzzerOff();
      return;
    }
    digitalWrite(BUZZER_PIN, (buzzerStep % 2 == 0) ? HIGH : LOW);
  }
}

void buzzerEffectLearningStart() { startBuzzerPattern(BUZZER_PATTERN_LEARNING_START); }
void buzzerEffectSuccess() { startBuzzerPattern(BUZZER_PATTERN_SUCCESS); }
void buzzerEffectError() { startBuzzerPattern(BUZZER_PATTERN_ERROR); }
void buzzerLearningWaiting() { startBuzzerPattern(BUZZER_PATTERN_WAITING); }

#pragma endregion }

/*************************************************************/
/*  SIREN ALARM                                              */
/*************************************************************/
#pragma region SIREN_ALARM {

void sirenOn() { digitalWrite(SIREN_PIN, SIREN_ACTIVE_LOW ? LOW : HIGH); }
void sirenOff() { digitalWrite(SIREN_PIN, SIREN_ACTIVE_LOW ? HIGH : LOW); }
void resetMotionDetector();

void startAlarm()
{
  if(systemState != SYSTEM_ACTIVE) { return; }
  if(alarmState == ALARM_ACTIVE) { return; }

  alarmState = ALARM_ACTIVE;
  sirenOn();
  Serial.println(F("!!! ALARM !!!"));
}
void muteAlarm()
{
  if(alarmState != ALARM_ACTIVE) { return; }

  sirenOff();
  alarmState     = ALARM_MUTED;
  sirenMuteTimer = millis();
  Serial.println(F("ALARM -> MUTED"));
}

void processSiren()
{
  if(alarmState != ALARM_MUTED) { return; }

  if(millis() - sirenMuteTimer >= SIREN_MUTE_DURATION_MS)
  {
    alarmState = ALARM_IDLE;
    resetMotionDetector();
    Serial.println(F("ALARM -> IDLE"));
  }
}

#pragma endregion }

/*************************************************************/
/*  EEPROM                                                   */
/*************************************************************/
#pragma region EEPROM {
#if ENABLE_EEPROM

int getRemoteEEPROMAddress(uint8_t buttonIndex) { return EEPROM_ADDRESS_REMOTE + (buttonIndex * sizeof(RemoteCode)); }

void saveRemoteCode(uint8_t buttonIndex)
{
  if(buttonIndex >= REMOTE_BUTTON_COUNT) { return; }
  int address = getRemoteEEPROMAddress(buttonIndex);
  EEPROM.put(address, remoteCodes[buttonIndex]);
}

bool loadRemoteCodes()
{
  byte magic;
  EEPROM.get(EEPROM_ADDRESS_MAGIC, magic);
  if(magic != EEPROM_MAGIC) { return false; }

  for(uint8_t i = 0; i < REMOTE_BUTTON_COUNT; i++)
  {
    EEPROM.get(getRemoteEEPROMAddress(i), remoteCodes[i]);
    if(!remoteCodes[i].valid || remoteCodes[i].value == 0) { return false; }
  }

  return true;
}

void initializeEEPROM()
{
  byte magic;
  EEPROM.get(EEPROM_ADDRESS_MAGIC, magic);

  if(magic != EEPROM_MAGIC || !loadRemoteCodes())
  {
    for(uint8_t i = 0; i < REMOTE_BUTTON_COUNT; i++)
    {
      remoteCodes[i].value = 0;
      remoteCodes[i].valid = false;
      saveRemoteCode(i);
    }
    EEPROM.put(EEPROM_ADDRESS_MAGIC, EEPROM_MAGIC);
  }
}

#endif
#pragma endregion }

/*************************************************************/
/*  SYSTEM CONTROL                                           */
/*************************************************************/
#pragma region SYSTEM_CONTROL {

void activateSystem()
{
  if(systemState == SYSTEM_ACTIVE) { return; }

  systemState = SYSTEM_ACTIVE;
  alarmState  = ALARM_IDLE;
  sirenOff();
  resetMotionDetector();
  buzzerEffectSuccess();
  Serial.println(F("SYSTEM -> ACTIVE"));
}
void deactivateSystem()
{
  if(systemState == SYSTEM_DEACTIVE) { return; }

  systemState = SYSTEM_DEACTIVE;
  alarmState  = ALARM_IDLE;
  sirenOff();
  resetMotionDetector();
  buzzerEffectSuccess();
  Serial.println(F("SYSTEM -> DEACTIVE"));
}

#pragma endregion }

/*************************************************************/
/*  ULTRASONIC                                               */
/*************************************************************/
#pragma region ULTRASONIC {

uint16_t readDistanceCM()
{
  digitalWrite(SRF05_TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(SRF05_TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(SRF05_TRIG_PIN, LOW);

  unsigned long duration = pulseIn(SRF05_ECHO_PIN, HIGH, ULTRASONIC_TIMEOUT_US);
  if(duration == 0) { return 0; }

  uint16_t distance = duration / 58UL;
  if(distance < 2 || distance > 400) { return 0; }
  return distance;
}

void resetMotionDetector()
{
  motionCalibrationSamples = 0;
  motionCalibrationCount   = 0;
  motionCalibrationTotal   = 0;
  motionBaselineCM         = 0;
  motionBaselineValid      = false;
  motionBaselineNoEcho     = false;
  motionEvidenceIndex      = 0;
  motionEvidenceCount      = 0;

  for(uint8_t i = 0; i < MOTION_CONFIRMATION_WINDOW; i++) { motionEvidence[i] = false; }
}

void processUltrasonic()
{
  unsigned long now = millis();
  if(now - lastUltrasonicRead < ULTRASONIC_INTERVAL_MS) { return; }
  lastUltrasonicRead = now;

  if(systemState != SYSTEM_ACTIVE || alarmState != ALARM_IDLE) { return; }

  uint16_t distance = readDistanceCM();
  if(motionCalibrationSamples < MOTION_CONFIRMATION_WINDOW)
  {
    motionCalibrationSamples++;
    if(distance > 0)
    {
      motionCalibrationTotal += distance;
      motionCalibrationCount++;
    }

    if(motionCalibrationSamples == MOTION_CONFIRMATION_WINDOW)
    {
      motionBaselineValid  = motionCalibrationCount >= 2;
      motionBaselineNoEcho = !motionBaselineValid;
      if(motionBaselineValid) { motionBaselineCM = motionCalibrationTotal / motionCalibrationCount; }
    }
    return;
  }

  bool motionDetected;
  if(motionBaselineNoEcho) { motionDetected = distance > 0; }
  else { motionDetected = distance == 0 || abs(static_cast<int>(distance) - static_cast<int>(motionBaselineCM)) >= MOTION_THRESHOLD_CM; }

  if(motionEvidence[motionEvidenceIndex]) { motionEvidenceCount--; }
  motionEvidence[motionEvidenceIndex] = motionDetected;
  if(motionDetected) { motionEvidenceCount++; }
  motionEvidenceIndex = (motionEvidenceIndex + 1) % MOTION_CONFIRMATION_WINDOW;

  if(motionEvidenceCount >= MOTION_CONFIRMATION_COUNT) { startAlarm(); }
}

#pragma endregion }

/*************************************************************/
/*  RF                                                       */
/*************************************************************/
#pragma region RF {

bool isSameRemoteCode(uint8_t buttonIndex)
{
  if(!remoteCodes[buttonIndex].valid) { return false; }
  if(rfReceiver.getReceivedValue() != remoteCodes[buttonIndex].value) { return false; }
  return true;
}

bool receiveRemoteCode(RemoteCode &code)
{
  if(!rfReceiver.available()) { return false; }

  unsigned long value = rfReceiver.getReceivedValue();
  if(value == 0)
  {
    rfReceiver.resetAvailable();
    return false;
  }

  code.value = value;
  code.valid = true;
  rfReceiver.resetAvailable();
  return true;
}

void processRemoteCommand()
{
  if(!rfReceiver.available()) { return; }

  unsigned long code = rfReceiver.getReceivedValue();
  if(code == 0)
  {
    rfReceiver.resetAvailable();
    return;
  }

  unsigned long now = millis();
  if(now - lastRfCommandTime < RF_DEBOUNCE_MS)
  {
    rfReceiver.resetAvailable();
    return;
  }
  lastRfCommandTime = now;

  if(isSameRemoteCode(REMOTE_BUTTON_1)) { activateSystem(); }
  else if(isSameRemoteCode(REMOTE_BUTTON_2)) { deactivateSystem(); }
  else if(isSameRemoteCode(REMOTE_BUTTON_3)) { muteAlarm(); }

  rfReceiver.resetAvailable();
}

#pragma endregion }

/*************************************************************/
/*  LEARNING                                                 */
/*************************************************************/
#pragma region LEARNING {
#if ENABLE_LEARNING

bool          learningMode          = false;
uint8_t       learningButtonIndex   = 0;
unsigned long learnButtonPressStart = 0;
bool          learnButtonWasPressed = false;
unsigned long learningWaitStarted   = 0;

void startLearning()
{
  if(learningMode) { return; }
  learningMode = true;

  learningButtonIndex      = REMOTE_BUTTON_1;
  alarmState               = ALARM_IDLE;
  learningCandidatePending = false;
  learningWaitStarted      = millis();
  sirenOff();
  resetMotionDetector();

  Serial.println();
  Serial.println(F("=============================="));
  Serial.println(F("REMOTE LEARNING STARTED"));
  Serial.println(F("Press REMOTE BUTTON 1"));
  Serial.println(F("=============================="));
  buzzerEffectLearningStart();
}
void finishLearning()
{
  learningMode             = false;
  learningCandidatePending = false;
  resetMotionDetector();

  Serial.println();
  Serial.println(F("=============================="));
  Serial.println(F("REMOTE LEARNING SUCCESS"));
  Serial.println(F("=============================="));
  buzzerEffectSuccess();
}
void abortLearning()
{
  learningMode             = false;
  learningCandidatePending = false;
  resetMotionDetector();

  Serial.println();
  Serial.println(F("REMOTE LEARNING ERROR"));
  buzzerEffectError();
}

void processLearning()
{
  RemoteCode receivedCode;
  if(receiveRemoteCode(receivedCode))
  {
    if(!learningCandidatePending || learningCandidateCode.value != receivedCode.value)
    {
      learningCandidateCode    = receivedCode;
      learningCandidatePending = true;
    }
    learningCandidateLastSeen = millis();
    learningWaitStarted       = learningCandidateLastSeen;
  }

  if(millis() - learningWaitStarted >= LEARN_CODE_TIMEOUT_MS)
  {
    abortLearning();
    return;
  }

  if(!learningCandidatePending || millis() - learningCandidateLastSeen < LEARN_CODE_QUIET_MS) { return; }

  remoteCodes[learningButtonIndex] = learningCandidateCode;
  saveRemoteCode(learningButtonIndex);
  learningCandidatePending = false;

  Serial.print(F("BUTTON "));
  Serial.print(learningButtonIndex + 1);
  Serial.println(F(" LEARNED"));

  learningButtonIndex++;
  if(learningButtonIndex >= REMOTE_BUTTON_COUNT)
  {
    finishLearning();
    return;
  }

  learningWaitStarted = millis();
  Serial.print(F("Press REMOTE BUTTON "));
  Serial.println(learningButtonIndex + 1);
  buzzerLearningWaiting();
}
void processLearnButton()
{
  bool pressed = digitalRead(LEARN_BUTTON_PIN) == LOW;
  if(pressed)
  {
    if(!learnButtonWasPressed)
    {
      learnButtonPressStart = millis();
      learnButtonWasPressed = true;
    }
    if(!learningMode && millis() - learnButtonPressStart >= LEARN_HOLD_TIME_MS) { startLearning(); }
  }
  else { learnButtonWasPressed = false; }
}

#endif
#pragma endregion }

/*************************************************************/
/*  SETUP / LOOP                                             */
/*************************************************************/
void setup()
{
  Serial.begin(9600);

  pinMode(SRF05_TRIG_PIN, OUTPUT);
  pinMode(SRF05_ECHO_PIN, INPUT);
  digitalWrite(SRF05_TRIG_PIN, LOW);

#if ENABLE_LEARNING
  pinMode(LEARN_BUTTON_PIN, INPUT_PULLUP);
#endif
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(SIREN_PIN, OUTPUT);

  buzzerOff();
  sirenOff();

#if ENABLE_EEPROM
  initializeEEPROM();
#else
  remoteCodes[REMOTE_BUTTON_1].value = BUTTON1_VALUE;
  remoteCodes[REMOTE_BUTTON_2].value = BUTTON2_VALUE;
  remoteCodes[REMOTE_BUTTON_3].value = BUTTON3_VALUE;
  for(uint8_t i = 0; i < REMOTE_BUTTON_COUNT; i++) remoteCodes[i].valid = true;
#endif

  rfReceiver.enableReceive(digitalPinToInterrupt(RF_RECEIVER_PIN));

  if(SYSTEM_DEFAULT_ACTIVE) { activateSystem(); }
}

void loop()
{
#if ENABLE_LEARNING
  // --------------------------------------------------------
  // Learn button always has priority
  // --------------------------------------------------------
  processLearnButton();

  // --------------------------------------------------------
  // Learning mode
  // --------------------------------------------------------
  if(learningMode)
  {
    processLearning();
    processBuzzer();
    return;
  }

#endif

  processRemoteCommand();
  processUltrasonic();
  processSiren();
  processBuzzer();
}
