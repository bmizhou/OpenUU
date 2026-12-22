import CoreGraphics
import Foundation

/// Pure geometry and oscillation-damping helpers for `ProxyWindowController` resize flows
/// (edge double-click / non-live zoom, live border drag, aspect settle fallback, and remote frame size sync).
enum ProxyWindowResizePolicy {
    /// Computes the aspect-corrected window frame after a user resize if the Host could not match
    /// the dragged aspect ratio (e.g., Full Desktop or a Windows app clamped by a headless / monitor-off display).
    /// Returns `nil` when no adjustment is needed.
    static func computeAspectSettleFrame(
        currentFrame: CGRect,
        localContentSize: CGSize,
        remoteLogicalSize: CGSize,
        visibleFrame: CGRect?,
        centerInVisibleFrame: Bool
    ) -> CGRect? {
        guard remoteLogicalSize.width > 10, remoteLogicalSize.height > 10 else { return nil }
        if abs(localContentSize.width - remoteLogicalSize.width) <= 6 &&
            abs(localContentSize.height - remoteLogicalSize.height) <= 6 {
            return nil
        }
        let remoteAspect = remoteLogicalSize.width / remoteLogicalSize.height
        let localAspect = localContentSize.width / max(1, localContentSize.height)
        guard abs(localAspect - remoteAspect) > 0.015 else { return nil }

        var fittedW = localContentSize.width
        var fittedH = round(fittedW / remoteAspect)
        if let visible = visibleFrame {
            let maxW = centerInVisibleFrame ? visible.width : max(200, visible.width - 20)
            let maxH = centerInVisibleFrame ? visible.height : max(200, visible.height - 20)
            if fittedW > maxW {
                fittedW = maxW
                fittedH = round(fittedW / remoteAspect)
            }
            if fittedH > maxH {
                fittedH = maxH
                fittedW = round(fittedH * remoteAspect)
            }
        }
        fittedW = max(160, round(fittedW))
        fittedH = max(100, round(fittedH))

        let newFrame: CGRect
        if centerInVisibleFrame, let visible = visibleFrame {
            let cx = round(visible.minX + (visible.width - fittedW) / 2)
            let cy = round(visible.minY + (visible.height - fittedH) / 2)
            newFrame = CGRect(x: cx, y: cy, width: fittedW, height: fittedH)
        } else {
            let topY = currentFrame.maxY
            var nextX = currentFrame.minX
            var nextY = topY - fittedH
            if let visible = visibleFrame {
                let maxX = max(visible.minX, visible.maxX - fittedW)
                let maxY = max(visible.minY, visible.maxY - fittedH)
                nextX = min(max(nextX, visible.minX), maxX)
                nextY = min(max(nextY, visible.minY), maxY)
            }
            newFrame = CGRect(x: round(nextX), y: round(nextY), width: fittedW, height: fittedH)
        }

        if abs(newFrame.minX - currentFrame.minX) <= 1 &&
            abs(newFrame.minY - currentFrame.minY) <= 1 &&
            abs(newFrame.width - currentFrame.width) <= 1 &&
            abs(newFrame.height - currentFrame.height) <= 1 {
            return nil
        }
        return newFrame
    }

    /// Computes the target frame when syncing a normal (non-popover) proxy window to a remote frame size.
    /// Anchors top-left on subsequent resizes so the window never jumps vertically against aspect-settle,
    /// and returns `nil` when the existing window already matches the target size within 2pt.
    static func computeRemoteSyncFrame(
        currentFrame: CGRect,
        targetSize: CGSize,
        visibleFrame: CGRect?,
        isFirstAutoSize: Bool,
        isCapsuleMaximized: Bool
    ) -> CGRect? {
        var targetW = max(50, round(targetSize.width))
        var targetH = max(50, round(targetSize.height))

        guard let visible = visibleFrame else {
            if !isFirstAutoSize &&
                abs(currentFrame.width - targetW) <= 2 &&
                abs(currentFrame.height - targetH) <= 2 {
                return nil
            }
            let topY = currentFrame.maxY
            return CGRect(x: round(currentFrame.minX), y: round(topY - targetH), width: targetW, height: targetH)
        }

        let maxW = isCapsuleMaximized ? visible.width : max(320, visible.width - 40)
        let maxH = isCapsuleMaximized ? visible.height : max(240, visible.height - 40)
        if targetW > maxW || targetH > maxH {
            let scale = min(maxW / targetW, maxH / targetH)
            targetW = floor(targetW * scale)
            targetH = floor(targetH * scale)
        }

        if !isFirstAutoSize && !isCapsuleMaximized &&
            abs(currentFrame.width - targetW) <= 2 &&
            abs(currentFrame.height - targetH) <= 2 {
            return nil
        }

        let nextX: CGFloat
        let nextY: CGFloat
        if isCapsuleMaximized {
            nextX = round(visible.minX + (visible.width - targetW) / 2)
            nextY = round(visible.minY + (visible.height - targetH) / 2)
        } else if isFirstAutoSize {
            let margin: CGFloat = 16
            let minX = visible.minX + margin
            let maxX = max(minX, visible.maxX - targetW - margin)
            let minY = visible.minY + margin
            let maxY = max(minY, visible.maxY - targetH - margin)
            nextX = min(max(currentFrame.minX, minX), maxX)
            nextY = min(max(currentFrame.minY, minY), maxY)
        } else {
            // Preserve top-left anchor on subsequent remote-driven resizes (consistent with aspect settle),
            // clamped inside the full visible frame without forcing an extra 16pt inward jump.
            let topY = currentFrame.maxY
            let maxX = max(visible.minX, visible.maxX - targetW)
            let maxY = max(visible.minY, visible.maxY - targetH)
            nextX = min(max(currentFrame.minX, visible.minX), maxX)
            nextY = min(max(topY - targetH, visible.minY), maxY)
        }

        let result = CGRect(x: round(nextX), y: round(nextY), width: targetW, height: targetH)
        if !isFirstAutoSize &&
            abs(result.minX - currentFrame.minX) <= 1 &&
            abs(result.minY - currentFrame.minY) <= 1 &&
            abs(result.width - currentFrame.width) <= 1 &&
            abs(result.height - currentFrame.height) <= 1 {
            return nil
        }
        return result
    }
}

/// Detects and suppresses rapid A -> B -> A remote frame-size ping-pong oscillations
/// (e.g., Windows headless / monitor-off DWM bounds alternating between extended and raw window rects).
struct RemoteFrameSizeOscillationGuard {
    private struct Entry {
        let size: CGSize
        let timestamp: Double
    }

    private var history: [Entry] = []
    private let windowSec: Double
    private let tolerancePt: CGFloat

    init(windowSec: Double = 1.8, tolerancePt: CGFloat = 2.0) {
        self.windowSec = windowSec
        self.tolerancePt = tolerancePt
    }

    mutating func reset() {
        history.removeAll(keepingCapacity: true)
    }

    /// Returns `true` if applying `size` at `now` is safe, or `false` if it would ping-pong back to a
    /// recently applied size within `windowSec`.
    mutating func shouldApply(size: CGSize, now: Double) -> Bool {
        history.removeAll { now - $0.timestamp > windowSec }
        if let last = history.last, Self.approxEqual(last.size, size, tolerance: tolerancePt) {
            return true
        }
        // If we already visited `size` earlier in the window (and moved away to a different size in between),
        // suppress the ping-pong bounce.
        if history.count >= 2 &&
            history.dropLast().contains(where: { Self.approxEqual($0.size, size, tolerance: tolerancePt) }) {
            return false
        }
        history.append(Entry(size: size, timestamp: now))
        if history.count > 4 {
            history.removeFirst(history.count - 4)
        }
        return true
    }

    private static func approxEqual(_ a: CGSize, _ b: CGSize, tolerance: CGFloat) -> Bool {
        abs(a.width - b.width) <= tolerance && abs(a.height - b.height) <= tolerance
    }
}
