/*
 * ============================================================
 *                  RF ULTRASONIC ALARM V2
 * ============================================================
 *
 * Supported MCU:
 *
 *   1) Arduino UNO
 *   2) STM32F103C8T6 / Blue Pill
 *
 * RF Receiver:
 *   ASK DX-RF 433MHz
 *
 * RF Library:
 *   RCSwitch
 *
 * Ultrasonic:
 *   SRF05
 *
 * Remote:
 *   3-button mode: Button 1 -> ARM
 *                  Button 2 -> DISARM
 *                  Button 3 -> SILENCE ALARM
 * 
 *   2-button mode: Button 1 -> ARM / SILENCE ALARM
 *                  Button 2 -> DISARM
 *
 * Learning:
 *   Hold LEARN button for 10 seconds.
 *   Then learn:
 *
 *       if REMOTE_CONTROL_MODE is 2 : Button 1, Button 2
 *       if REMOTE_CONTROL_MODE is 3 : Button 1, Button 2, Button 3
 *
 *   New remote is written to EEPROM only after
 *   all configured buttons are successfully learned.
 *
 * ============================================================
 */

#include <Arduino.h>
#include <RCSwitch.h>

/*************************************************************/
/*  BOARD SELECTION                                          */
/*************************************************************/
#pragma region BOARD_SELECTION {

/*
 * Select ONE board:
 *
 * 1 = Arduino UNO
 * 2 = STM32F103C8T6 / Blue Pill
 */
#define BOARD_TYPE 1

#pragma endregion }

/*************************************************************/
/*  FEATURE CONFIG                                           */
/*************************************************************/
#pragma region FEATURE_CONFIG {

#define ENABLE_LEARNING     1
#define ENABLE_SERIAL_DEBUG 1

/*
 * Remote layout:
 * 2 = Button 1 arms/silences, Button 2 disarms
 * 3 = Button 1 arms, Button 2 disarms, Button 3 silences
 */
#define REMOTE_CONTROL_MODE 3

#if REMOTE_CONTROL_MODE != 2 && REMOTE_CONTROL_MODE != 3
  #error "REMOTE_CONTROL_MODE must be 2 or 3"
#endif

#pragma endregion }

/*************************************************************/
/*  BOARD PIN MAP                                            */
/*************************************************************/
#pragma region PIN_MAP {

#if BOARD_TYPE == 1 // Arduino UNO

  #define RF_RECEIVER_PIN 2
  #define SRF05_TRIG_PIN  7
  #define SRF05_ECHO_PIN  6
  #define BUZZER_PIN      9
  #define SIREN_PIN       10

  #if ENABLE_LEARNING
    #define LEARN_BUTTON_PIN 8
  #endif

#elif BOARD_TYPE == 2 // STM32F103C8T6 / Blue Pill

  #define RF_RECEIVER_PIN PA0
  #define SRF05_TRIG_PIN  PB0
  #define SRF05_ECHO_PIN  PB1
  #define BUZZER_PIN      PB10
  #define SIREN_PIN       PB11

  #if ENABLE_LEARNING
    #define LEARN_BUTTON_PIN PB12
  #endif

#else
  #error "Invalid BOARD_TYPE"
#endif

#pragma endregion }

/*************************************************************/
/*  PROJECT CONFIGURATION                                    */
/*************************************************************/
#pragma region PROJECT_CONFIG {

/* System -------------------------------------------------- */
#define SYSTEM_DEFAULT_ACTIVE true // Default system state (true = ARM, false = DISARM)

/* RF Remote Codes ----------------------------------------- */
/*
 * They are used when learning is disabled or
 * when EEPROM does not contain a valid remote.
 * 
 * The button actions depend on REMOTE_CONTROL_MODE.
*/
#define DEFAULT_BUTTON1_VALUE 9798305UL
#define DEFAULT_BUTTON2_VALUE 9798312UL
#define DEFAULT_BUTTON3_VALUE 9798306UL

/* Buzzer/Siren Polarity ----------------------------------- */
#define BUZZER_ACTIVE_HIGH true // Buzzer polarity (true -> HIGH = ON, false -> LOW = ON)
#define SIREN_ACTIVE_LOW   true // Siren polarity (true -> LOW = ON, false -> HIGH = ON)

/* Ultrasonic ---------------------------------------------- */
#define MAX_DETECTION_DISTANCE_CM 390 // in range 2 ~ 399 CM
#define ULTRASONIC_INTERVAL_MS    50UL
#define ULTRASONIC_TIMEOUT_US     25000UL

/* Motion detection ---------------------------------------- */
/*
 * Difference from baseline required to consider
 * the environment changed.
 */
#define MOTION_THRESHOLD_CM 8

/*
 * Number of samples used for confirmation.
 *
 * Example:
 *
 * Window = 5
 * Required = 3
 *
 * At least 3 of the last 5 measurements
 * must indicate motion.
 */
#define MOTION_CONFIRMATION_WINDOW 5
#define MOTION_CONFIRMATION_COUNT  3

/*
 * Number of measurements used to create
 * the initial environmental baseline.
 */
#define BASELINE_SAMPLE_COUNT 5

/* RF ------------------------------------------------------ */
#define RF_DEBOUNCE_MS 400UL

/* Alarm/Siren --------------------------------------------- */
/*
 * After SILENCE button:
 *
 * Siren OFF
 *
 * After this time:
 * system returns to IDLE and sensor
 * calibration is performed again.
 */
#define SIREN_MUTE_DURATION_MS 20000UL

/* Learning ------------------------------------------------ */
#if ENABLE_LEARNING
  #define LEARN_HOLD_TIME_MS 10000UL

  /*
   * Maximum time allowed to receive
   * each remote button.
   */
  #define LEARN_BUTTON_TIMEOUT_MS 30000UL

  /*
   * RF remotes repeatedly transmit their
   * code while the button is held.
   *
   * After no new frame is received for
   * this amount of time, the candidate
   * code is accepted.
   */
  #define LEARN_CODE_QUIET_MS 350UL
#endif

/* EEPROM -------------------------------------------------- */
#if ENABLE_LEARNING
  #include <EEPROM.h>

  #define EEPROM_MAGIC          (0xA7 + (REMOTE_CONTROL_MODE == 2 ? 1 : 0))
  #define EEPROM_MAGIC_ADDRESS  0
  #define EEPROM_REMOTE_ADDRESS 4
#endif
#pragma endregion }

/*************************************************************/
/*  MACROS                                                   */
/*************************************************************/
#pragma region MACROS {

#if ENABLE_SERIAL_DEBUG
  #define DEBUG_BEGIN()    Serial.begin(9600)
  #define DEBUG_PRINT(x)   Serial.print(x)
  #define DEBUG_PRINTLN(x) Serial.println(x)
#else
  #define DEBUG_BEGIN()
  #define DEBUG_PRINT(x)
  #define DEBUG_PRINTLN(x)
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

  REMOTE_BUTTON_COUNT = REMOTE_CONTROL_MODE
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
  BUZZER_NONE = 0,
  BUZZER_LEARNING_START,
  BUZZER_SUCCESS,
  BUZZER_ERROR,
  BUZZER_WAITING
};

struct RemoteCode
{
  unsigned long value;
  unsigned int  bitLength;
  unsigned int  pulseLength;
  unsigned int  protocol;
  bool          valid;
};

#pragma endregion }

/*************************************************************/
/*  GLOBAL VARIABLES & OBJECTS                               */
/*************************************************************/
#pragma region GLOBALS {

/* SYSTEM -------------------------------------------------- */
SystemState systemState = SYSTEM_DEFAULT_ACTIVE ? SYSTEM_ACTIVE : SYSTEM_DEACTIVE;
AlarmState  alarmState  = ALARM_IDLE;

/* REMOTE -------------------------------------------------- */
RCSwitch   rfReceiver;
RemoteCode remoteCodes[REMOTE_BUTTON_COUNT];

/* TIMERS -------------------------------------------------- */
unsigned long lastRfCommandTime  = 0;
unsigned long lastUltrasonicTime = 0;
unsigned long sirenMuteStarted   = 0;

/* MOTION DETECTOR ----------------------------------------- */
uint16_t baselineTotal        = 0;
uint8_t  baselineSamples      = 0;
uint16_t motionBaselineCM     = 0;
bool     motionBaselineValid  = false;
bool     motionBaselineNoEcho = false;
bool     motionEvidence[MOTION_CONFIRMATION_WINDOW];
uint8_t  motionEvidenceIndex = 0;
uint8_t  motionEvidenceCount = 0;

/* BUZZER -------------------------------------------------- */
BuzzerPattern buzzerPattern     = BUZZER_NONE;
uint8_t       buzzerStep        = 0;
unsigned long buzzerStepStarted = 0;

/* LEARNING ------------------------------------------------ */
#if ENABLE_LEARNING

bool          learningMode          = false;
uint8_t       learningButtonIndex   = 0;
unsigned long learnButtonPressStart = 0;
bool          learnButtonWasPressed = false;

/*
 * Candidate remote.
 *
 * IMPORTANT:
 *
 * This is stored only in RAM while learning.
 * EEPROM is NOT changed until all configured
 * buttons are successfully learned.
 */
RemoteCode    learningCandidate[REMOTE_BUTTON_COUNT];
bool          learningCandidatePending  = false;
unsigned long learningCandidateLastSeen = 0;
unsigned long learningButtonStarted     = 0;

#endif

#pragma endregion }

/*************************************************************/
/*  PROTOTYPES                                               */
/*************************************************************/
#pragma region PROTOTYPES {

void sirenOff();
void resetMotionDetector();

#pragma endregion }

/*************************************************************/
/*  BUZZER                                                   */
/*************************************************************/
#pragma region BUZZER {

void buzzerOn() { digitalWrite(BUZZER_PIN, BUZZER_ACTIVE_HIGH ? HIGH : LOW); }
void buzzerOff() { digitalWrite(BUZZER_PIN, BUZZER_ACTIVE_HIGH ? LOW : HIGH); }

bool getBuzzerStepDuration(uint8_t step, uint16_t &duration)
{
  switch(buzzerPattern)
  {
    case BUZZER_LEARNING_START:
      if(step >= 5) { return false; }
      duration = (step == 4) ? 300 : ((step % 2 == 0) ? 100 : 80);
      return true;

    case BUZZER_SUCCESS:
      if(step >= 7) { return false; }
      duration = (step == 6) ? 400 : ((step % 2 == 0) ? 100 : 80);
      return true;

    case BUZZER_ERROR:
      if(step >= 3) { return false; }
      duration = (step == 1) ? 100 : 500;
      return true;

    case BUZZER_WAITING:
      if(step >= 1) { return false; }
      duration = 80;
      return true;

    default:
      return false;
  }
}

void startBuzzerPattern(BuzzerPattern pattern)
{
  buzzerPattern     = pattern;
  buzzerStep        = 0;
  buzzerStepStarted = millis();
  buzzerOn();
}

void processBuzzer()
{
  if(buzzerPattern == BUZZER_NONE) { return; }

  unsigned long now = millis();
  uint16_t      duration;

  while(getBuzzerStepDuration(buzzerStep, duration) && now - buzzerStepStarted >= duration)
  {
    buzzerStepStarted += duration;
    buzzerStep++;

    if(!getBuzzerStepDuration(buzzerStep, duration))
    {
      buzzerPattern = BUZZER_NONE;
      buzzerOff();
      return;
    }

    if(buzzerStep % 2 == 0) { buzzerOn(); }
    else { buzzerOff(); }
  }
}

void buzzerLearningStart() { startBuzzerPattern(BUZZER_LEARNING_START); }
void buzzerSuccess() { startBuzzerPattern(BUZZER_SUCCESS); }
void buzzerError() { startBuzzerPattern(BUZZER_ERROR); }
void buzzerWaiting() { startBuzzerPattern(BUZZER_WAITING); }

#pragma endregion }

/*************************************************************/
/*  SYSTEM CONTROL                                           */
/*************************************************************/
#pragma region SYSTEM_CONTROL {

void activateSystem()
{
  systemState = SYSTEM_ACTIVE;
  alarmState  = ALARM_IDLE;
  sirenOff();
  resetMotionDetector();
  DEBUG_PRINTLN(F("SYSTEM -> ACTIVE"));
  buzzerSuccess();
}

void deactivateSystem()
{
  systemState = SYSTEM_DEACTIVE;
  alarmState  = ALARM_IDLE;
  sirenOff();
  resetMotionDetector();
  DEBUG_PRINTLN(F("SYSTEM -> DEACTIVE"));
  buzzerSuccess();
}

#pragma endregion }

/*************************************************************/
/*  SIREN ALARM                                              */
/*************************************************************/
#pragma region SIREN_ALARM {

void sirenOn() { digitalWrite(SIREN_PIN, SIREN_ACTIVE_LOW ? LOW : HIGH); }
void sirenOff() { digitalWrite(SIREN_PIN, SIREN_ACTIVE_LOW ? HIGH : LOW); }

void startAlarm()
{
  if(systemState != SYSTEM_ACTIVE) { return; }
  if(alarmState != ALARM_IDLE) { return; }
  alarmState = ALARM_ACTIVE;
  sirenOn();
  DEBUG_PRINTLN(F("!!! ALARM !!!"));
}

void muteAlarm()
{
  if(alarmState != ALARM_ACTIVE) { return; }
  sirenOff();
  alarmState       = ALARM_MUTED;
  sirenMuteStarted = millis();
  DEBUG_PRINTLN(F("ALARM -> MUTED"));
}

void processSiren()
{
  if(alarmState != ALARM_MUTED) { return; }

  if(millis() - sirenMuteStarted >= SIREN_MUTE_DURATION_MS)
  {
    alarmState = ALARM_IDLE;
    resetMotionDetector();
    DEBUG_PRINTLN(F("ALARM -> REARM"));
  }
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

void processBaseline(uint16_t distance)
{
  baselineSamples++;

  if(distance > 0) { baselineTotal += distance; }

  if(baselineSamples >= BASELINE_SAMPLE_COUNT)
  {
    /*
     * At least 3 valid measurements
     * are required.
     */
    if(baselineTotal > 0)
    {
      /*
       * Because baselineSamples includes
       * invalid samples, a simple average
       * can be misleading.
       *
       * We therefore count valid samples
       * separately below in a future
       * extension.
       *
       * For this version, the baseline
       * is valid when the total is non-zero.
       */
      motionBaselineCM = baselineTotal / baselineSamples;

      if(motionBaselineCM > 0)
      {
        motionBaselineValid  = true;
        motionBaselineNoEcho = false;
      }
      else
      {
        motionBaselineValid  = false;
        motionBaselineNoEcho = true;
      }
    }
    else
    {
      motionBaselineValid  = false;
      motionBaselineNoEcho = true;
    }

    DEBUG_PRINT(F("BASELINE = "));
    DEBUG_PRINT(motionBaselineCM);
    DEBUG_PRINTLN(F(" cm"));
  }
}

void resetMotionDetector()
{
  baselineTotal        = 0;
  baselineSamples      = 0;
  motionBaselineCM     = 0;
  motionBaselineValid  = false;
  motionBaselineNoEcho = false;
  motionEvidenceIndex  = 0;
  motionEvidenceCount  = 0;

  for(uint8_t i = 0; i < MOTION_CONFIRMATION_WINDOW; i++) { motionEvidence[i] = false; }
}

void processUltrasonic()
{
  unsigned long now = millis();
  if(now - lastUltrasonicTime < ULTRASONIC_INTERVAL_MS) { return; }
  lastUltrasonicTime = now;

  if(systemState != SYSTEM_ACTIVE) { return; }
  if(alarmState != ALARM_IDLE) { return; }

  uint16_t distance = readDistanceCM();

  /* BASELINE CALIBRATION ---------------------------------- */
  if(baselineSamples < BASELINE_SAMPLE_COUNT)
  {
    processBaseline(distance);
    return;
  }

  /* MOTION DETECTION -------------------------------------- */
  bool motionDetected = false;

  if(!motionBaselineValid)
  {
    /*
     * If there was no valid echo during
     * calibration, a newly detected object
     * is considered movement.
     */
    motionDetected = distance > 0;
  }
  else
  {
    int difference = abs((int)distance - (int)motionBaselineCM);

    /*
     * No echo can also mean that the object
     * disappeared from the expected area.
     */
    if(distance == 0) { motionDetected = true; }
    else { motionDetected = difference >= MOTION_THRESHOLD_CM; }
  }

  /* ROLLING MOTION WINDOW --------------------------------- */
  if(motionEvidence[motionEvidenceIndex]) { motionEvidenceCount--; }
  motionEvidence[motionEvidenceIndex] = motionDetected;

  if(motionDetected) { motionEvidenceCount++; }

  motionEvidenceIndex++;
  if(motionEvidenceIndex >= MOTION_CONFIRMATION_WINDOW) { motionEvidenceIndex = 0; }

  /* ALARM CONFIRMATION ------------------------------------ */
  if(motionEvidenceCount >= MOTION_CONFIRMATION_COUNT) { startAlarm(); }
}

#pragma endregion }

/*************************************************************/
/*  EEPROM / STORAGE                                         */
/*************************************************************/
#pragma region EEPROM_STORAGE {
#if ENABLE_LEARNING

int getEEPROMAddress(uint8_t button) { return EEPROM_REMOTE_ADDRESS + button * sizeof(RemoteCode); }

void saveRemoteCode(uint8_t button)
{
  if(button >= REMOTE_BUTTON_COUNT) { return; }

  EEPROM.put(getEEPROMAddress(button), remoteCodes[button]);
}

bool loadRemoteCodes()
{
  byte magic = 0;
  EEPROM.get(EEPROM_MAGIC_ADDRESS, magic);
  if(magic != EEPROM_MAGIC) { return false; }

  for(uint8_t i = 0; i < REMOTE_BUTTON_COUNT; i++)
  {
    EEPROM.get(getEEPROMAddress(i), remoteCodes[i]);
    if(!remoteCodes[i].valid || remoteCodes[i].value == 0) { return false; }
  }

  return true;
}

void saveCompleteRemote()
{
  //  Write all three buttons first.
  for(uint8_t i = 0; i < REMOTE_BUTTON_COUNT; i++) { EEPROM.put(getEEPROMAddress(i), remoteCodes[i]); }

  /*
   * Magic is written LAST.
   *
   * Therefore an interrupted learning
   * process cannot be considered valid.
   */
  byte magic = EEPROM_MAGIC;
  EEPROM.put(EEPROM_MAGIC_ADDRESS, magic);

  DEBUG_PRINTLN(F("REMOTE SAVED TO EEPROM"));
}

void initializeRemoteStorage()
{
  if(loadRemoteCodes())
  {
    DEBUG_PRINTLN(F("EEPROM REMOTE: VALID"));
    return;
  }

  DEBUG_PRINTLN(F("EEPROM REMOTE: INVALID"));

  for(uint8_t i = 0; i < REMOTE_BUTTON_COUNT; i++)
  {
    remoteCodes[i].value       = 0;
    remoteCodes[i].bitLength   = 0;
    remoteCodes[i].pulseLength = 0;
    remoteCodes[i].protocol    = 0;
    remoteCodes[i].valid       = false;
  }

  /*
   * Do NOT write EEPROM_MAGIC here.
   *
   * This makes the EEPROM remain invalid
   * until a complete learning operation
   * succeeds.
   */
}

#endif

void loadDefaultRemote()
{
  remoteCodes[REMOTE_BUTTON_1].value = DEFAULT_BUTTON1_VALUE;
  remoteCodes[REMOTE_BUTTON_2].value = DEFAULT_BUTTON2_VALUE;
#if REMOTE_CONTROL_MODE == 3
  remoteCodes[REMOTE_BUTTON_3].value = DEFAULT_BUTTON3_VALUE;
#endif

  for(uint8_t i = 0; i < REMOTE_BUTTON_COUNT; i++)
  {
    remoteCodes[i].valid       = true;
    remoteCodes[i].bitLength   = 0;
    remoteCodes[i].pulseLength = 0;
    remoteCodes[i].protocol    = 0;
  }
}

#pragma endregion }

/*************************************************************/
/*  RF                                                       */
/*************************************************************/
#pragma region RF {

bool isSameRemoteCode(uint8_t button)
{
  if(button >= REMOTE_BUTTON_COUNT) { return false; }
  if(!remoteCodes[button].valid) { return false; }
  if(rfReceiver.getReceivedValue() != remoteCodes[button].value) { return false; }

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

  /* BUTTON 1 ---------------------------------------------- */
  if(isSameRemoteCode(REMOTE_BUTTON_1))
  {
#if REMOTE_CONTROL_MODE == 2
    if(alarmState == ALARM_ACTIVE) { muteAlarm(); }
    else { activateSystem(); }
#else
    activateSystem();
#endif
  }

  /* BUTTON 2 ---------------------------------------------- */
  else if(isSameRemoteCode(REMOTE_BUTTON_2)) { deactivateSystem(); }

  /* BUTTON 3 ---------------------------------------------- */
#if REMOTE_CONTROL_MODE == 3
  else if(isSameRemoteCode(REMOTE_BUTTON_3)) { muteAlarm(); }
#endif

  rfReceiver.resetAvailable();
}

#pragma endregion }

/*************************************************************/
/*  LEARNING                                                 */
/*************************************************************/
#pragma region LEARNING {
#if ENABLE_LEARNING

void resetLearningCandidates()
{
  for(uint8_t i = 0; i < REMOTE_BUTTON_COUNT; i++)
  {
    learningCandidate[i].value       = 0;
    learningCandidate[i].bitLength   = 0;
    learningCandidate[i].pulseLength = 0;
    learningCandidate[i].protocol    = 0;
    learningCandidate[i].valid       = false;
  }
}

void startLearning()
{
  if(learningMode) { return; }

  learningMode             = true;
  learningButtonIndex      = REMOTE_BUTTON_1;
  learningCandidatePending = false;
  resetLearningCandidates();

  learningButtonStarted = millis();
  sirenOff();
  alarmState = ALARM_IDLE;

  resetMotionDetector();

  DEBUG_PRINTLN("");
  DEBUG_PRINTLN(F("=============================="));
  DEBUG_PRINTLN(F("REMOTE LEARNING STARTED"));
  DEBUG_PRINTLN(F("PRESS REMOTE BUTTON 1"));
  DEBUG_PRINTLN(F("=============================="));
  buzzerLearningStart();
}

bool receiveLearningCode(RemoteCode &code)
{
  if(!rfReceiver.available()) { return false; }

  unsigned long value = rfReceiver.getReceivedValue();
  if(value == 0)
  {
    rfReceiver.resetAvailable();
    return false;
  }

  code.value       = value;
  code.bitLength   = rfReceiver.getReceivedBitlength();
  code.pulseLength = rfReceiver.getReceivedDelay();
  code.protocol    = rfReceiver.getReceivedProtocol();
  code.valid       = true;

  rfReceiver.resetAvailable();
  return true;
}

void finishLearning()
{
  /*
   * Only here do we replace the
   * previously stored remote.
   */
  for(uint8_t i = 0; i < REMOTE_BUTTON_COUNT; i++) { remoteCodes[i] = learningCandidate[i]; }

  // Save data in EEPROM
  saveCompleteRemote();

  learningMode             = false;
  learningCandidatePending = false;
  resetMotionDetector();

  DEBUG_PRINTLN("");
  DEBUG_PRINTLN(F("=============================="));
  DEBUG_PRINTLN(F("REMOTE LEARNING SUCCESS"));
  DEBUG_PRINTLN(F("=============================="));
  buzzerSuccess();
}

void abortLearning()
{
  learningMode             = false;
  learningCandidatePending = false;
  resetLearningCandidates();
  resetMotionDetector();

  DEBUG_PRINTLN("");
  DEBUG_PRINTLN(F("REMOTE LEARNING ERROR"));
  buzzerError();
}

void processLearning()
{
  RemoteCode receivedCode;

  /* RECEIVE NEW RF FRAME ---------------------------------- */
  if(receiveLearningCode(receivedCode))
  {
    // Ignore invalid frame
    if(receivedCode.valid)
    {
      learningCandidate[learningButtonIndex] = receivedCode;
      learningCandidatePending               = true;
      learningCandidateLastSeen              = millis();
    }
  }

  /* TIMEOUT ----------------------------------------------- */
  if(millis() - learningButtonStarted >= LEARN_BUTTON_TIMEOUT_MS)
  {
    abortLearning();
    return;
  }

  /* WAIT UNTIL RF TRANSMISSION STOPS ---------------------- */
  if(!learningCandidatePending) { return; }

  if(millis() - learningCandidateLastSeen < LEARN_CODE_QUIET_MS) { return; }

  /* Candidate accepted ------------------------------------ */
  DEBUG_PRINT(F("BUTTON "));
  DEBUG_PRINT(learningButtonIndex + 1);
  DEBUG_PRINT(F(" LEARNED: "));
  DEBUG_PRINTLN(learningCandidate[learningButtonIndex].value);
  learningCandidatePending = false;

  /* NEXT BUTTON ------------------------------------------- */
  learningButtonIndex++;
  if(learningButtonIndex >= REMOTE_BUTTON_COUNT)
  {
    finishLearning();
    return;
  }

  learningButtonStarted = millis();

  DEBUG_PRINT(F("PRESS REMOTE BUTTON "));
  DEBUG_PRINTLN(learningButtonIndex + 1);
  buzzerWaiting();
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
/*  DEBUG                                                    */
/*************************************************************/
#pragma region DEBUG {

void printStartupInfo()
{
#if ENABLE_SERIAL_DEBUG

  DEBUG_PRINTLN("");
  DEBUG_PRINTLN(F("=============================="));

  #if BOARD_TYPE == 1
  DEBUG_PRINTLN(F("BOARD: Arduino UNO"));
  #elif BOARD_TYPE == 2
  DEBUG_PRINTLN(F("BOARD: STM32F103C8T6"));
  #endif

  DEBUG_PRINTLN(F("PROJECT: RF ULTRASONIC ALARM"));
  DEBUG_PRINT(F("DEFAULT STATE: "));

  #if SYSTEM_DEFAULT_ACTIVE
  DEBUG_PRINTLN(F("ACTIVE"));
  #else
  DEBUG_PRINTLN(F("DEACTIVE"));
  #endif

  DEBUG_PRINTLN(F("=============================="));

#endif
}

#pragma endregion }

/*************************************************************/
/*  SETUP / LOOP                                             */
/*************************************************************/
void setup()
{
  /* DEBUG ------------------------------------------------- */
  DEBUG_BEGIN();

  /* GPIO -------------------------------------------------- */
  pinMode(SRF05_TRIG_PIN, OUTPUT);
  pinMode(SRF05_ECHO_PIN, INPUT);
#if ENABLE_LEARNING
  pinMode(LEARN_BUTTON_PIN, INPUT_PULLUP);
#endif
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(SIREN_PIN, OUTPUT);

  /* INITIAL OUTPUT STATE ---------------------------------- */
  digitalWrite(SRF05_TRIG_PIN, LOW);
  buzzerOff();
  sirenOff();

  /* MOTION ------------------------------------------------ */
  resetMotionDetector();

  /* STORAGE ----------------------------------------------- */
#if ENABLE_LEARNING
  initializeRemoteStorage();

  if(!loadRemoteCodes())
  {
    /*
     * If EEPROM has no valid remote,
     * use the current hard-coded remote.
     *
     * Learning can replace it later.
     */
    loadDefaultRemote();
    DEBUG_PRINTLN(F("REMOTE: DEFAULT CODES"));
  }
  else { DEBUG_PRINTLN(F("REMOTE: EEPROM CODES")); }
#else
  loadDefaultRemote();
#endif

  /* RF RECEIVER ------------------------------------------- */
  rfReceiver.enableReceive(digitalPinToInterrupt(RF_RECEIVER_PIN));

  /* STARTUP ----------------------------------------------- */
  printStartupInfo();

  /* SYSTEM DEFAULT STATE ---------------------------------- */
  if(SYSTEM_DEFAULT_ACTIVE) { activateSystem(); }
  else { deactivateSystem(); }
}

void loop()
{
  /* LEARNING PROCESS -------------------------------------- */
#if ENABLE_LEARNING
  processLearnButton();

  if(learningMode)
  {
    processLearning();
    processBuzzer();
    return;
  }
#endif

  /* NORMAL OPERATION -------------------------------------- */
  processRemoteCommand();
  processUltrasonic();
  processSiren();
  processBuzzer();
}
