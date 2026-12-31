#ifndef GRAPHICSREADER_H
#define GRAPHICSREADER_H

#include "dapclient.h"
#include "graphicsdata.h"
#include <QPointer>
#include <QQueue>
#include <functional>

namespace DebugGraphics {

// A read is atomic. Discard its callbacks and unfinished data on any change of
// stop, frame, client or inputs. Expired DAP references never enter a snapshot.
class Reader : public QObject {
  Q_OBJECT

public:
  using QObject::QObject;
  void read(DapClient *client, int frame, const Inputs &inputs);
  void cancel();
  bool busy() const { return m_client; }

signals:
  void ready(const DebugGraphics::Snapshot &snapshot);
  void failed(const QString &message);

private:
  using Values = QList<DapVariable>;
  using Callback = std::function<void(const Values &)>;
  struct Job {
    int reference;
    int count;
    QString filter;
    Callback receive;
  };

  void evaluate(const QString &expression,
                std::function<void(const DapVariable &)> receive);
  void readArray(const QString &name, int limit, Callback receive);
  void expand(const DapVariable &value, int limit, Callback receive,
              int depth = 0);
  void pump();
  void receive(int seq, const Values &values);
  void reject(int seq, const QString &message);
  void fail(const QString &message);
  void readPositions(const Values &values);
  void readMatrix(const Values &values, bool rowMajor);
  void readIndices(const Values &values);
  void readPixels(const DapVariable &value);
  void readBlock(const QString &address);
  void receiveBlock(int seq, const DapMemoryChunk &chunk);

  QPointer<DapClient> m_client;
  int m_frame = -1;
  Inputs m_inputs;
  Snapshot m_result;
  QHash<int, Callback> m_pending;
  QQueue<Job> m_queue;
  PixelLayout m_layout;
  int m_memorySeq = 0;
  int m_expected = 0;
  QString m_address;
  QByteArray m_bytes;
};

} // namespace DebugGraphics
#endif
