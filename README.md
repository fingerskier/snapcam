# Snapcam

Look through a webcam, take a snapshot or record a video. Made for a camera
on a cord that you point at things: it starts on the external camera when one
is plugged in, not the one built into the laptop.

Snapshots go to `~/Pictures/cam/` and are the camera's own JPEG, untouched.
Videos go to `~/Videos/cam/` as H.264 MP4 with sound from the default
microphone.

| Key | Does |
| --- | --- |
| Space | Take a snapshot |
| Ctrl+C | Copy the picture to the clipboard |
| R | Start or stop recording |
| C | Next camera |
| O | Open the folder |
| T | Try the camera again |
| ? | Show or hide the help |
| Q | Quit |

## Build

    bin/build     # build/snapcam
    bin/test
    bin/install   # package and install, so it shows in the launcher

Needs Qt 6 (base, declarative, multimedia, wayland) and `ffmpeg`.

## How it works

One `ffmpeg` process owns the camera and streams its JPEG frames to the app.
The preview decodes them, a snapshot saves one as is, and a recording pipes
them to a second `ffmpeg` that encodes the file, so recording never
interrupts the view.

Only one program can read a camera at a time. If something else has it,
Snapcam says which program and offers to try again, and opening Snapcam twice
brings the first window forward.

## License

Apache 2.0. The theme and translation code comes from Omacut and Monologue
under the MIT License; see `NOTICE`.
