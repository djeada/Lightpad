#include "graphicsreader.h"

#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <utility>

namespace DebugGraphics {
namespace {
constexpr int ConcurrentRequests = 8;
// The base64 reply must fit inside the client's DAP message limit.
constexpr int BlockSize = 256 * 1024;
constexpr int MaxScalars = 4096;

bool number(const DapVariable &value, float *result) {
  bool ok = false;
  *result = value.value.toFloat(&ok);
  return ok;
}

bool indexed(const DapVariable &value) {
  static const QRegularExpression index(QStringLiteral(R"(^(?:\[\d+\]|\d+)$)"));
  return index.match(value.name).hasMatch();
}

bool position(const QList<DapVariable> &fields, QVector4D *point) {
  *point = QVector4D(0, 0, 0, 1);
  if (!fields.isEmpty() && indexed(fields.first())) {
    if (fields.size() < 2 || fields.size() > 4)
      return false;
    for (int i = 0; i < fields.size(); ++i)
      if (!number(fields.at(i), &(*point)[i]))
        return false;
    return true;
  }
  bool x = false, y = false;
  for (const auto &field : fields) {
    if (field.name.size() != 1)
      continue;
    const int i = QStringLiteral("xyzw").indexOf(field.name);
    if (i < 0)
      continue;
    if (!number(field, &(*point)[i]))
      return false;
    x |= i == 0;
    y |= i == 1;
  }
  return x && y;
}
} // namespace

void Reader::cancel() {
  if (m_client)
    disconnect(m_client, nullptr, this, nullptr);
  m_client.clear();
  m_pending.clear();
  m_queue.clear();
  m_memorySeq = 0;
  m_bytes.clear();
  m_result = {};
}

void Reader::read(DapClient *client, int frame, const Inputs &inputs) {
  cancel();
  const QString problem = inputs.validate();
  if (!problem.isEmpty())
    return fail(problem);
  if (!client || frame < 0 || client->state() != DapClient::State::Stopped)
    return fail(tr("Pause in the frame that owns these values."));
  if (!inputs.pixels.isEmpty() && !client->supportsReadMemoryRequest())
    return fail(tr(
        "This adapter cannot read memory. Clear Pixels to inspect geometry."));

  m_client = client;
  m_frame = frame;
  m_inputs = inputs;
  connect(client, &DapClient::inspectionInvalidated, this, &Reader::cancel);
  connect(client, &DapClient::stateChanged, this,
          [this](DapClient::State state) {
            if (state != DapClient::State::Stopped)
              cancel();
          });
  connect(client, &QObject::destroyed, this, &Reader::cancel);
  connect(client, &DapClient::evaluateValueReceived, this,
          [this](int seq, const DapVariable &value) {
            if (m_pending.contains(seq))
              receive(seq, {value});
          });
  connect(client, &DapClient::evaluateResponseError, this,
          [this](int seq, const QString &expression, const QString &message) {
            if (m_pending.contains(seq))
              reject(seq, tr("%1 — %2").arg(expression, message));
          });
  connect(client, &DapClient::inspectionVariablesReceived, this,
          &Reader::receive);
  connect(client, &DapClient::inspectionVariablesFailed, this, &Reader::reject);
  connect(client, &DapClient::memoryReceived, this, &Reader::receiveBlock);
  connect(client, &DapClient::memoryFailed, this, &Reader::reject);

  if (!inputs.vertices.isEmpty())
    readArray(inputs.vertices, MaxScalars,
              [this](const Values &items) { readPositions(items); });
  if (!inputs.indices.isEmpty())
    readArray(inputs.indices, MaxIndices,
              [this](const Values &items) { readIndices(items); });
  if (!inputs.matrix.isEmpty())
    evaluate(inputs.matrix, [this](const DapVariable &v) {
      const bool rows = m_inputs.rowMajor && !v.type.contains("QMatrix4x4");
      expand(v, 16,
             [this, rows](const Values &items) { readMatrix(items, rows); });
    });
  if (!inputs.pixels.isEmpty())
    evaluate(inputs.pixels, [this](const DapVariable &v) { readPixels(v); });
}

void Reader::evaluate(const QString &expression,
                      std::function<void(const DapVariable &)> receive) {
  const int seq =
      m_client->evaluate(expression, m_frame, QStringLiteral("hover"));
  m_pending.insert(seq, [receive = std::move(receive)](const Values &values) {
    receive(values.first());
  });
}

void Reader::readArray(const QString &name, int limit, Callback receive) {
  evaluate(name, [this, name, limit,
                  receive = std::move(receive)](const DapVariable &value) {
    // Prefer indexed children supplied by a pretty printer. Otherwise use
    // Qt 6's debug fields and a length-checked GDB artificial array. Calling
    // operator[] on a non-const QList could detach the paused program's data.
    static const QRegularExpression qtList(
        R"(^(?:const\s+)?Q(?:List|Vector)(?:<.*>)?\s*(?:const)?\s*&?$)");
    if (value.indexedVariables > 0 || m_client->adapterId() != "cppdbg-gdb" ||
        !qtList.match(value.type).hasMatch()) {
      expand(value, limit, receive);
      return;
    }
    evaluate(
        QStringLiteral("(%1).d.size").arg(name),
        [this, name, limit, receive](const DapVariable &size) {
          bool ok = false;
          const auto count = size.value.toInt(&ok);
          if (!ok || count <= 0 || count > limit)
            return fail(
                tr("Expected 1 to %1 elements in %2.").arg(limit).arg(name));
          evaluate(QStringLiteral("*(%1).d.ptr@%2").arg(name).arg(count),
                   [this, count, receive](const DapVariable &array) {
                     expand(array, count, receive);
                   });
        });
  });
}

void Reader::expand(const DapVariable &value, int limit, Callback receive,
                    int depth) {
  if (!m_client)
    return;
  if (depth > 4 || value.variablesReference <= 0 ||
      (value.hasIndexedVariables && value.indexedVariables == 0 &&
       value.hasNamedVariables && value.namedVariables == 0)) {
    return fail(
        tr("Cannot expand %1. Use a non-empty array with debug information.")
            .arg(value.type));
  }
  const int count = value.indexedVariables > 0 ? value.indexedVariables
                                               : value.namedVariables;
  const QString filter = value.indexedVariables > 0 && value.namedVariables > 0
                             ? QStringLiteral("indexed")
                             : QString();
  if (count > limit)
    return fail(tr("%1 has %2 entries. The limit here is %3.")
                    .arg(value.type)
                    .arg(count)
                    .arg(limit));
  // GDB rejects a page extending past the last child. Other adapters may
  // omit counts altogether, so ask for one extra and detect truncation.
  m_queue.enqueue(
      {value.variablesReference, count > 0 ? count : limit + 1, filter,
       [this, receive = std::move(receive), depth, limit, count,
        type = value.type](const Values &items) {
         if (items.isEmpty() || items.size() > limit ||
             (count > 0 && items.size() != count))
           return fail(
               tr("Incomplete or oversized data for %1. Try a smaller array.")
                   .arg(type));
         if (indexed(items.first())) {
           // Never shift indices when an adapter omits an unreadable entry
           // or includes a synthetic child in a page of array elements.
           for (int i = 0; i < items.size(); ++i) {
             const QString &name = items.at(i).name;
             if (name != QString::number(i) && name != QString("[%1]").arg(i))
               return fail(tr("Missing or out-of-order element [%1] in %2.")
                               .arg(i)
                               .arg(type));
           }
           receive(items);
           return;
         }
         // Follow actual debugger fields, never assume an ABI offset or call
         // accessors on the paused thread.
         for (const auto &item : items) {
           if ((type.contains("QMatrix4x4") && item.name == "m") ||
               (type.contains("QVector") && item.name == "v") ||
               (items.size() == 1 &&
                (item.name == "_M_elems" || item.name == "__elems_" ||
                 (item.name == "value" && type.contains('&')))) ||
               item.name == "position" || item.name == "pos") {
             expand(item, limit, receive, depth + 1);
             return;
           }
         }
         receive(items);
       }});
}

void Reader::pump() {
  while (m_client && !m_queue.isEmpty() &&
         m_pending.size() < ConcurrentRequests) {
    Job job = m_queue.dequeue();
    const int seq =
        m_client->inspectVariables(job.reference, job.filter, 0, job.count);
    if (seq <= 0)
      return fail(tr("The selected frame is no longer available."));
    m_pending[seq] = std::move(job.receive);
  }
  if (m_client && m_pending.isEmpty() && m_queue.isEmpty() && !m_memorySeq) {
    const Snapshot result = std::move(m_result);
    cancel();
    emit ready(result);
  }
}

void Reader::receive(int seq, const Values &values) {
  if (auto callback = m_pending.take(seq)) {
    callback(values);
    pump();
  }
}

void Reader::reject(int seq, const QString &message) {
  if ((m_memorySeq && seq == m_memorySeq) || m_pending.contains(seq))
    fail(message);
}

void Reader::fail(const QString &message) {
  cancel();
  emit failed(message);
}

void Reader::readPositions(const Values &values) {
  if (!indexed(values.first()))
    return fail(tr("Vertices must be an array of positions or records with a "
                   "position field."));
  if (values.first().variablesReference > 0) {
    if (values.size() > MaxVertices)
      return fail(tr("Use an array of up to %1 vertices.").arg(MaxVertices));
    m_result.positions.resize(values.size());
    for (int i = 0; i < values.size() && m_client; ++i) {
      expand(values.at(i), 32, [this, i](const Values &fields) {
        if (!position(fields, &m_result.positions[i]))
          fail(tr("Vertex %1 needs x/y, a vector or a position field.").arg(i));
      });
    }
    return;
  }
  const int components = m_inputs.components;
  const int stride = m_inputs.stride ? m_inputs.stride : components;
  if (values.size() % stride != 0 || values.size() / stride > MaxVertices)
    return fail(tr("Check the stride in Layout. Use whole records and at most "
                   "%1 vertices.")
                    .arg(MaxVertices));
  for (int start = m_inputs.offset; start < values.size(); start += stride) {
    QVector4D p(0, 0, 0, 1);
    for (int i = 0; i < components; ++i)
      if (!number(values.at(start + i), &p[i]))
        return fail(tr("Cannot read position component [%1].").arg(start + i));
    m_result.positions << p;
  }
}

void Reader::readMatrix(const Values &values, bool rowMajor) {
  m_result.hasMatrix = true;
  const auto store = [this, rowMajor](int outer, int inner,
                                      const DapVariable &v) {
    float element;
    if (!number(v, &element) || !std::isfinite(element)) {
      fail(tr("The transform contains unreadable or non-finite elements."));
      return false;
    }
    m_result.matrix(rowMajor ? outer : inner, rowMajor ? inner : outer) =
        element;
    return true;
  };
  if (values.size() == 16 && indexed(values.first())) {
    for (int i = 0; i < 16; ++i)
      if (!store(i / 4, i % 4, values.at(i)))
        return;
  } else if (values.size() == 4 && indexed(values.first())) {
    for (int i = 0; i < 4 && m_client; ++i)
      expand(values.at(i), 4, [this, i, store](const Values &row) {
        if (row.size() != 4 || !indexed(row.first()))
          return fail(tr("Expected a 4 × 4 transform."));
        for (int j = 0; j < 4; ++j)
          if (!store(i, j, row.at(j)))
            return;
      });
  } else {
    fail(tr("Matrix needs a QMatrix4x4 or a [16] or [4][4] array."));
  }
}

void Reader::readIndices(const Values &values) {
  for (const auto &value : values) {
    bool ok = false;
    const int index = value.value.section(' ', 0, 0).toInt(&ok, 0);
    if (!ok || !indexed(value))
      return fail(tr("Indices must be an array of integers."));
    m_result.indices << index;
  }
}

void Reader::readPixels(const DapVariable &value) {
  static const QRegularExpression byteArray(
      R"(^(?:const\s+)?QByteArray\s*(?:const)?\s*&?$)");
  const bool qt = byteArray.match(value.type).hasMatch();
  const QString error =
      m_layout.resolve(qt ? QStringLiteral("char *") : value.type, m_inputs);
  if (!error.isEmpty())
    return fail(error);
  if (qt) {
    evaluate(QStringLiteral("(%1).d.size").arg(m_inputs.pixels),
             [this](const DapVariable &size) {
               bool ok = false;
               const auto bytes = size.value.toLongLong(&ok);
               if (!ok || bytes < m_layout.byteCount)
                 return fail(tr(
                     "This layout would read past the end of the QByteArray."));
               evaluate(QStringLiteral("(%1).d.ptr").arg(m_inputs.pixels),
                        [this](const DapVariable &pointer) {
                          readBlock(pointer.memoryReference);
                        });
             });
  } else if (value.type.contains('*')) {
    readBlock(value.memoryReference);
  } else {
    evaluate(QStringLiteral("&(%1)").arg(m_inputs.pixels),
             [this](const DapVariable &pointer) {
               readBlock(pointer.memoryReference);
             });
  }
}

void Reader::readBlock(const QString &address) {
  if (address.isEmpty() || address == "0x0")
    return fail(tr("The debugger did not provide a valid pixel address."));
  m_address = address;
  m_expected = qMin(BlockSize, m_layout.byteCount - int(m_bytes.size()));
  m_memorySeq = m_client->readMemory(address, m_expected, m_bytes.size());
}

void Reader::receiveBlock(int seq, const DapMemoryChunk &chunk) {
  if (!m_memorySeq || seq != m_memorySeq)
    return;
  m_memorySeq = 0;
  if (chunk.unreadableBytes || chunk.data.size() != m_expected)
    return fail(
        tr("Incomplete pixel buffer at byte %1. Check its size and stride.")
            .arg(m_bytes.size()));
  m_bytes += chunk.data;
  if (m_bytes.size() < m_layout.byteCount)
    return readBlock(m_address);
  m_result.image = m_layout.decode(m_bytes);
  if (m_result.image.isNull())
    return fail(tr("Could not decode the pixel buffer."));
  pump();
}
} // namespace DebugGraphics
