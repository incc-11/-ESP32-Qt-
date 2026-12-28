#ifndef LINEBUFFER_H
#define LINEBUFFER_H

#include <QByteArray>

#include "protocol.h"

// 字节流 -> 行（NDJSON 分帧）。监控端 DeviceSession 与模拟端 NodeSim 共用同一套分帧规则，
// 避免两边对半包/超长帧/缓冲溢出的处理不一致。非 QObject，纯数据逻辑，可放在任意线程。
class LineBuffer
{
public:
    // 追加新读到的字节；超过缓冲上限时清空并返回 false（调用方应报"缓冲溢出"）
    bool append(const QByteArray &data)
    {
        m_buf.append(data);
        if (m_buf.size() > Protocol::kMaxBufferBytes) {
            m_buf.clear();
            return false;
        }
        return true;
    }

    // 取出下一行（不含换行符，已去掉 '\r'）。
    // 返回 false 表示缓冲里暂时没有完整的一行（半包残留）。
    // tooLong 为 true 表示该行超过单帧上限，调用方应丢弃并报"帧超长"。
    bool nextLine(QByteArray *line, bool *tooLong = nullptr)
    {
        const int pos = m_buf.indexOf(Protocol::kLineEnd);
        if (pos < 0)
            return false;
        QByteArray l = m_buf.left(pos);
        m_buf.remove(0, pos + 1);
        if (l.endsWith('\r'))
            l.chop(1);
        if (tooLong)
            *tooLong = (l.size() > Protocol::kMaxFrameBytes);
        if (line)
            *line = l;
        return true;
    }

    void clear() { m_buf.clear(); }
    int size() const { return m_buf.size(); }

private:
    QByteArray m_buf;
};

#endif // LINEBUFFER_H
