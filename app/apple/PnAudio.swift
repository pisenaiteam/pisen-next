import AVFoundation

/// 放一段短音频：语音回复、录音回放。一次只放一段，新的顶掉旧的。
@MainActor
final class PnAudio: NSObject, AVAudioPlayerDelegate {
  private var player: AVAudioPlayer?
  private var timer: Timer?

  func play(_ data: Data) throws {
    stop()
    #if os(iOS)
    // 静音开关打开时也要能听：是用户自己点的播放。
    try AVAudioSession.sharedInstance().setCategory(.playback, mode: .spokenAudio)
    try AVAudioSession.sharedInstance().setActive(true)
    #endif
    let p = try AVAudioPlayer(data: data)
    p.delegate = self
    guard p.play() else { throw PnFail("failed", "audio play") }
    player = p
    timer = Timer.scheduledTimer(withTimeInterval: 0.2, repeats: true) { [weak self] _ in
      MainActor.assumeIsolated {
        guard let self, let p = self.player else { return }
        self.report(p.currentTime)
      }
    }
  }

  func stop() {
    timer?.invalidate()
    timer = nil
    player?.stop()
    player = nil
  }

  private func report(_ seconds: TimeInterval) {
    PnNative.shared.emit("audio", ["ms": Int(seconds * 1000)])
  }

  nonisolated func audioPlayerDidFinishPlaying(_ p: AVAudioPlayer, successfully flag: Bool) {
    let total = p.duration
    let id = ObjectIdentifier(p)
    Task { @MainActor in
      guard let now = player, ObjectIdentifier(now) == id else { return }
      stop()
      report(total)
      #if os(iOS)
      // 还给被我们压低的音乐。
      try? AVAudioSession.sharedInstance().setActive(false, options: .notifyOthersOnDeactivation)
      #endif
    }
  }
}
