# Cry classifier results (28 December 2026)

## Setup
- Model: scikit-learn random forest (300 trees), balanced class weights
- Features: mean and spread of 32 log band energies per 1 s window (16 kHz mono), loudness normalized
- Data: ESC-50 (CC BY-NC), prepared by `server/ml/get_esc50.py`; train and test do not share source recordings
- Threshold: 0.4

## Per 1 s window (720 test windows)

| Actual \ Predicted | Non-cry | Cry |
|---|---|---|
| Non-cry (615) | 562 | 53 |
| Cry (105) | 39 | 66 |

| Class | Precision | Recall | F1 |
|---|---|---|---|
| Non-cry | 0.94 | 0.91 | 0.92 |
| Cry | 0.55 | 0.63 | 0.59 |

Accuracy is 0.87. Labeling every window "non-cry" would already score 0.85, so accuracy says little here.

## Per clip, with the alert rule (2 consecutive windows)

| Test clips | Raised an alert | Did not |
|---|---|---|
| Cry (21) | 13 (62 % detected) | 8 missed |
| Non-cry (123) | 9 (7.3 % false alerts) | 114 |

At clip level, precision is 0.59, recall 0.62 and F1 0.60.

## Failures
- Missed cries: 39 of 105 windows (37 %). 27 of them come from two source recordings (5-198411 and 1-22694).
- False positives: 53 of 615 windows (8.6 %). The most frequent were laughing, pouring water, dog, hen, hand saw and sneezing.

## Limitations
- ESC-50 audio is not recorded by the board's microphone.
- ESC-50 has no proper speech, music or silence set.
- Test clips cut from the same source recording are not independent.
- No separate validation set was used for the threshold.
- Clip results are from files, not from sound captured by the board.