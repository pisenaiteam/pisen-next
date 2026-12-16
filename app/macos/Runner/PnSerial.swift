import FlutterMacOS
import Foundation

/// 产线用的 USB 串口（lib/host/serial.dart），只有桌面版有。同一时间只开一个。
@MainActor
final class PnSerial {
  private var io: DispatchIO?
  /// 系统手里还有没有没放掉的文件。
  private let held = DispatchGroup()

  static func list() -> [String] {
    let names = (try? FileManager.default.contentsOfDirectory(atPath: "/dev")) ?? []
    return names.filter { $0.hasPrefix("cu.usbmodem") }.sorted().map { "/dev/\($0)" }
  }

  /// 读到的字节按到的顺序报「usb」事件；拔掉、对方关了，报一条不带 data 的。
  func open(_ path: String) async throws {
    // 等上一个放手的时候，别处可能又开了一个，所以要再看一眼。
    repeat { await close() } while io != nil
    // 非阻塞：有的串口会一直等载波信号，普通打开会卡死在这里。
    let fd = Darwin.open(path, O_RDWR | O_NOCTTY | O_NONBLOCK)
    guard fd >= 0 else { throw PnFail("failed", String(cString: strerror(errno))) }
    var t = termios()
    guard tcgetattr(fd, &t) == 0 else {
      Darwin.close(fd)
      throw PnFail("failed", "not a serial port")
    }
    // 原样收发：不改换行、不回显、不认控制字符。
    cfmakeraw(&t)
    t.c_cflag |= tcflag_t(CLOCAL | CREAD)
    tcsetattr(fd, TCSANOW, &t)
    // 不许别的程序（比如还开着的串口监视器）同时读，不然两边各拿到一半。
    _ = ioctl(fd, TIOCEXCL)

    held.enter()
    let port = DispatchIO(type: .stream, fileDescriptor: fd, queue: .main) { [held] _ in
      Darwin.close(fd)
      held.leave()
    }
    port.setLimit(lowWater: 1)
    io = port
    port.read(offset: 0, length: .max, queue: .main) { [weak self] done, data, _ in
      MainActor.assumeIsolated {
        guard let self, self.io === port else { return }
        if let data, !data.isEmpty { PnNative.shared.emit("usb", ["data": FlutterStandardTypedData(bytes: Data(data))]) }
        if done {
          self.drop()
          PnNative.shared.emit("usb")
        }
      }
    }
  }

  /// 全部写进系统才返回。
  func write(_ data: Data) async throws {
    guard let io else { throw PnFail("closed", "usb") }
    let body = data.withUnsafeBytes { DispatchData(bytes: $0) }
    try await withCheckedThrowingContinuation { (c: CheckedContinuation<Void, Error>) in
      io.write(offset: 0, data: body, queue: .main) { done, _, err in
        guard done else { return }
        if err == 0 { c.resume() } else { c.resume(throwing: PnFail("closed", String(cString: strerror(err)))) }
      }
    }
  }

  /// 文件真的关掉才返回。系统要过几毫秒才放手，口又是独占的，没等到就再开会报「忙」。
  func close() async {
    drop()
    await withCheckedContinuation { c in held.notify(queue: .main) { c.resume() } }
  }

  private func drop() {
    io?.close(flags: .stop)
    io = nil
  }
}
