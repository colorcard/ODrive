"""Play a finite test tone or a short host-scheduled sequence over Fibre."""

import argparse
from enum import IntEnum
import time


class Status(IntEnum):
    COMPLETED = 6
    STOPPED = 7
    FAULT = 8


IDLE = 1


def play_note(axis, frequency, amplitude, duration):
    audio = axis.motor_audio
    if axis.current_state != IDLE or axis.motor.is_armed:
        raise RuntimeError("Axis must be idle and disarmed")
    if not 20.0 <= frequency <= audio.maximum_frequency:
        raise ValueError(f"{frequency:g} Hz exceeds the current frequency range")
    watchdog_enabled = axis.config.enable_watchdog
    if watchdog_enabled:
        axis.watchdog_feed()
    if not audio.start(frequency, amplitude, duration):
        raise RuntimeError(f"start rejected: request_error={int(audio.request_error)}")

    try:
        deadline = time.monotonic() + duration + 2.0
        while time.monotonic() < deadline:
            status = int(audio.status)
            if axis.current_state == IDLE and status in (Status.COMPLETED, Status.STOPPED, Status.FAULT):
                if status != Status.COMPLETED:
                    raise RuntimeError(
                        f"Playback stopped: status={status}, reason={int(audio.stop_reason)}, "
                        f"audio_error={int(audio.error)}, axis_error=0x{int(axis.error):x}, "
                        f"motor_error=0x{int(axis.motor.error):x}, encoder_error=0x{int(axis.encoder.error):x}"
                    )
                print(
                    f"{frequency:g} Hz: {audio.elapsed_time:.3f} s, "
                    f"max audio update {audio.max_update_ticks} timer ticks; PWM disarmed"
                )
                return
            if watchdog_enabled:
                axis.watchdog_feed()
            time.sleep(0.015)
        raise TimeoutError("No terminal audio state before timeout")
    finally:
        if int(audio.status) not in (Status.COMPLETED, Status.STOPPED, Status.FAULT):
            audio.stop()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--serial-number", required=True)
    parser.add_argument("--confirm-bench", action="store_true",
                        help="Confirm the fixed, unloaded motor and low-current bench are ready")
    parser.add_argument("demo", choices=("single", "sequence"))
    args = parser.parse_args()
    if not args.confirm_bench:
        parser.error("Remove propellers and other loads, fix the motor, confirm low-current limits, then pass --confirm-bench")

    import odrive

    device = odrive.find_any(serial_number=args.serial_number, timeout=8)
    axis = device.axis0
    if args.demo == "single":
        play_note(axis, 80.0, 0.05, 0.20)
        return

    # The host supplies the next note only after the preceding session disarms.
    # The firmware generates every sample within a note.
    for frequency, amplitude, duration in [(65.0, 0.05, 0.18), (0, 0, 0.12), (82.0, 0.05, 0.18), (98.0, 0.05, 0.22)]:
        if frequency == 0:
            time.sleep(duration)
        else:
            play_note(axis, frequency, amplitude, duration)


if __name__ == "__main__":
    main()
