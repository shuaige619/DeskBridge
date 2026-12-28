/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "arch/Arch.h"
#include "base/Log.h"
#include "net/ISocketMultiplexerJob.h"
#include "net/SecureSocket.h"
#include "net/SocketMultiplexer.h"

#include <QSemaphore>
#include <QTest>

namespace {

// Hold the multiplexer inside poll, with its job list locked. Let the write
// become ready precisely when removeSocket wakes the poll during close().
class PausedPollArch final : public Arch
{
public:
  int pollSocket(PollEntry entries[], int, double) override
  {
    polling.release();
    m_wake.acquire();
    entries[0].m_revents = PollEventMask::Out;
    return 1;
  }

  void unblockPollSocket(ArchThread) override
  {
    if (wakeOnClose)
      m_wake.release();
  }

  QSemaphore polling;
  bool wakeOnClose = false;

private:
  QSemaphore m_wake;
};

class PendingWrite final : public ISocketMultiplexerJob
{
public:
  PendingWrite(SecureSocket &socket, bool &finished) : m_socket(socket), m_finished(finished)
  {
  }

  ISocketMultiplexerJob *run(bool, bool, bool) override
  {
    int written = 0;
    m_socket.secureWrite("x", 1, written);
    m_finished = true;
    return nullptr;
  }

  ArchSocket getSocket() const override { return nullptr; }
  bool isReadable() const override { return false; }
  bool isWritable() const override { return true; }

private:
  SecureSocket &m_socket;
  bool &m_finished;
};

} // namespace

class SecureSocketTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void closeAllowsPendingWriteToFinish()
  {
    PausedPollArch arch;
    arch.init();
    Log log;
    SocketMultiplexer multiplexer;
    bool finished = false;
    SecureSocket socket(nullptr, &multiplexer, IArchNetwork::AddressFamily::INet6);
    // Only initialize the context. secureWrite takes the TLS lock but has
    // no negotiated session to write to, so no connection is needed.
    socket.initSsl(true);
    multiplexer.addSocket(&socket, new PendingWrite(socket, finished));
    const bool polling = arch.polling.tryAcquire(1, 3000);
    arch.wakeOnClose = true;
    QVERIFY(polling);

    socket.close();

    QVERIFY(finished);
    QVERIFY(socket.isFatal());
  }
};

QTEST_GUILESS_MAIN(SecureSocketTests)
#include "SecureSocketTests.moc"
