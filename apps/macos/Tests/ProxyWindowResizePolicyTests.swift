import CoreGraphics
import Foundation

// Regression tests for Issue #96 (macOS -> Windows window resize jitter):
// - Aspect settle clamps inside visibleFrame and anchors top-left cleanly without oscillating.
// - Remote sync skips no-op setFrame calls when window already matches target size, and anchors top-left.
// - RemoteFrameSizeOscillationGuard suppresses rapid A -> B -> A ping-pong bounds (e.g. headless Windows DWM).

private func check(_ condition: @autoclosure () -> Bool, _ message: String, file: StaticString = #file, line: UInt = #line) {
    if !condition() {
        fputs("FAIL [\(file):\(line)]: \(message)\n", stderr)
        exit(1)
    }
}

@main
struct ProxyWindowResizePolicyTests {
    static func main() {
        let visible = CGRect(x: 0, y: 25, width: 1512, height: 920)

        // 1. Edge double-click expands window vertically to full visible height while Windows monitor-off host
        //    clamps remote size to 1024x768 (4:3). Aspect settle snaps height back, anchored at top-left,
        //    and stays strictly inside visibleFrame.
        let expandedFrame = CGRect(x: 120, y: 25, width: 1024, height: 920)
        let settled = ProxyWindowResizePolicy.computeAspectSettleFrame(
            currentFrame: expandedFrame,
            localContentSize: expandedFrame.size,
            remoteLogicalSize: CGSize(width: 1024, height: 768),
            visibleFrame: visible,
            centerInVisibleFrame: false
        )
        check(settled != nil, "stretched vertical frame must settle back to remote 4:3 aspect")
        if let settled {
            check(settled.width == 1024 && settled.height == 768, "expected 1024x768, got \(settled.size)")
            check(settled.maxY == expandedFrame.maxY, "top edge must remain anchored (expected \(expandedFrame.maxY), got \(settled.maxY))")
            check(settled.minY >= visible.minY && settled.maxY <= visible.maxY, "settled frame must remain inside visibleFrame")

            // Calling settle again on the settled frame must be a strict no-op (zero oscillation).
            let secondSettle = ProxyWindowResizePolicy.computeAspectSettleFrame(
                currentFrame: settled,
                localContentSize: settled.size,
                remoteLogicalSize: CGSize(width: 1024, height: 768),
                visibleFrame: visible,
                centerInVisibleFrame: false
            )
            check(secondSettle == nil, "settled frame must not re-trigger setFrame")
        }

        // 2. If a window near the bottom edge settles taller than remaining space below topY,
        //    it must clamp cleanly inside visibleFrame instead of extending below visible.minY.
        let lowFrame = CGRect(x: 120, y: 25, width: 1000, height: 300)
        let clampedSettle = ProxyWindowResizePolicy.computeAspectSettleFrame(
            currentFrame: lowFrame,
            localContentSize: lowFrame.size,
            remoteLogicalSize: CGSize(width: 1000, height: 750),
            visibleFrame: visible,
            centerInVisibleFrame: false
        )
        check(clampedSettle != nil, "squashed window should settle to 4:3")
        if let clampedSettle {
            check(clampedSettle.minY >= visible.minY, "clamped settle must not go below visible.minY")
            check(clampedSettle.maxY <= visible.maxY, "clamped settle must not exceed visible.maxY")
        }

        // 3. Subsequent remote sync with matching size (even when user placed window flush against screen edge)
        //    must return nil so it never yanks the window inward by 16pt.
        let flushFrame = CGRect(x: 0, y: 25, width: 1024, height: 768)
        let noopSync = ProxyWindowResizePolicy.computeRemoteSyncFrame(
            currentFrame: flushFrame,
            targetSize: CGSize(width: 1024, height: 768),
            visibleFrame: visible,
            isFirstAutoSize: false,
            isCapsuleMaximized: false
        )
        check(noopSync == nil, "matching remote size must not yank flush-positioned window")

        // 4. Subsequent remote sync with a real height change preserves top-left anchor (consistent with aspect settle).
        let resizedSync = ProxyWindowResizePolicy.computeRemoteSyncFrame(
            currentFrame: CGRect(x: 100, y: 150, width: 1024, height: 768),
            targetSize: CGSize(width: 1024, height: 600),
            visibleFrame: visible,
            isFirstAutoSize: false,
            isCapsuleMaximized: false
        )
        check(resizedSync != nil, "real remote size change must produce a target frame")
        if let resizedSync {
            check(resizedSync.maxY == 150 + 768, "remote sync must keep topY anchored (expected 918, got \(resizedSync.maxY))")
            check(resizedSync.height == 600, "expected height 600, got \(resizedSync.height)")
        }

        // 5. Oscillation guard: A -> B -> A within 1.8s is suppressed; after window expires or reset(), allowed again.
        var guardState = RemoteFrameSizeOscillationGuard(windowSec: 1.8, tolerancePt: 2.0)
        let sizeA = CGSize(width: 1024, height: 768)
        let sizeB = CGSize(width: 1038, height: 775) // +14x7 DWM shadow border delta
        check(guardState.shouldApply(size: sizeA, now: 10.0) == true, "initial size A must apply")
        check(guardState.shouldApply(size: sizeB, now: 10.2) == true, "first transition A -> B must apply")
        check(guardState.shouldApply(size: sizeA, now: 10.4) == false, "rapid ping-pong B -> A must be suppressed")
        check(guardState.shouldApply(size: sizeA, now: 11.0) == false, "continued ping-pong within window must stay suppressed")
        check(guardState.shouldApply(size: sizeA, now: 12.5) == true, "size A after cooldown window expires must apply")

        guardState.reset()
        check(guardState.shouldApply(size: sizeA, now: 13.0) == true, "after reset, A must apply")
        check(guardState.shouldApply(size: sizeB, now: 13.1) == true, "after reset, B must apply")

        print("ProxyWindowResizePolicyTests: ALL PASSED")
    }
}
