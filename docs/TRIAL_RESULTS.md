# Cry alert trials on the board (28 December 2026)

## Method
A PC speaker played crying clips from the ESC-50 test set near the board, one clip on repeat for up to 60 s per trial (`server/run_trials.py`), with 75 s between trials. The time is from the start of playback to the cry event on the server (threshold 0.3, 2 cry windows in a row). Phone notification time was not measured by the script.

## Results

| | ESC-50 model | After adding board recordings to training |
|---|---|---|
| Detected | 2 of 10 | 6 of 10 |
| Missed | 8 | 4 |
| Delays (s) | 21, 59 | 10, 36, 18, 56, 19, 23 |
| Median delay (s) | 40 | 21 |

Board recordings added to training: 97 in the cry folder and 71 in the non-cry folder, made by playing training clips through the speaker.

## Window results on the ESC-50 test files (threshold 0.4)

| | Before | After |
|---|---|---|
| Cry windows detected (of 105) | 66 | 62 |
| False alarms (of 615 non-cry) | 53 | 46 |

## Limitations
- Each run chose its 10 clips at random, so the two runs did not necessarily use the same clips.
- Ten trials is a small sample.
- The test set was used in more than one round of changes (features, threshold, training data), so these results are likely optimistic.
- Played-back audio is not a real infant in a real room.
- Board recordings may include quiet or background moments labelled with the folder's class.
- False alarms on the board (speech, music, noise, silence) are not covered here.
