/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2013-2016 Symless Ltd.
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 *
 * This package is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "inputleap/StreamChunker.h"

#include "inputleap/FileChunk.h"
#include "inputleap/ClipboardChunk.h"
#include "inputleap/protocol_types.h"
#include "base/EventTypes.h"
#include "base/Event.h"
#include "base/IEventQueue.h"
#include "base/EventTypes.h"
#include "base/Log.h"
#include "base/String.h"

#include <fstream>
#include <stdexcept>
#include <cstdlib>

namespace inputleap {

static const size_t g_chunkSize = 32 * 1024; //32kb

// Clipboard: pedacos maiores = menos eventos na fila do mouse por troca = menos
// trava na borda ao cruzar com uma imagem grande copiada. Ajustavel por
// INPUTLEAP_CLIP_CHUNK_KB (KB); default 32 KB, o tamanho original (1 MB nao
// resolvia a trava e arriscava o cliente stock). Nao afeta envio de arquivo.
static size_t clipboard_chunk_size()
{
    static const size_t sz = [] {
        size_t kb = 32;
        if (const char* env = std::getenv("INPUTLEAP_CLIP_CHUNK_KB")) {
            long v = std::atol(env);
            if (v >= 1 && v <= 65536) {
                kb = static_cast<size_t>(v);
            }
        }
        return kb * 1024;
    }();
    return sz;
}

bool StreamChunker::s_isChunkingFile = false;
bool StreamChunker::s_interruptFile = false;

void StreamChunker::sendFile(const char* filename, IEventQueue* events,
                             const EventTarget* event_target)
{
    s_isChunkingFile = true;

    std::fstream file(filename, std::ios::in | std::ios::binary);

    if (!file.is_open()) {
        throw std::runtime_error("failed to open file");
    }

    // check file size
    file.seekg (0, std::ios::end);
    size_t size = static_cast<size_t>(file.tellg());

    // send first message (file size)
    auto size_message = FileChunk::start(size);

    events->add_event(EventType::FILE_CHUNK_SENDING, event_target,
                      create_event_data<FileChunk>(size_message));

    // send chunk messages with a fixed chunk size
    size_t sentLength = 0;
    size_t chunkSize = g_chunkSize;
    file.seekg (0, std::ios::beg);

    while (true) {
        if (s_interruptFile) {
            s_interruptFile = false;
            LOG_DEBUG("file transmission interrupted");
            break;
        }

        events->add_event(EventType::FILE_KEEPALIVE, event_target);

        // make sure we don't read too much from the mock data.
        if (sentLength + chunkSize > size) {
            chunkSize = size - sentLength;
        }

        char* chunkData = new char[chunkSize];
        file.read(chunkData, chunkSize);
        std::uint8_t* data = reinterpret_cast<std::uint8_t*>(chunkData);
        FileChunk fileChunk = FileChunk::data(data, chunkSize);
        delete[] chunkData;

        events->add_event(EventType::FILE_CHUNK_SENDING, event_target,
                          create_event_data<FileChunk>(fileChunk));

        sentLength += chunkSize;
        file.seekg (sentLength, std::ios::beg);

        if (sentLength == size) {
            break;
        }
    }

    // send last message
    FileChunk end = FileChunk::end();

    events->add_event(EventType::FILE_CHUNK_SENDING, event_target,
                      create_event_data<FileChunk>(end));

    file.close();

    s_isChunkingFile = false;
}

void StreamChunker::sendClipboard(std::string& data, std::size_t size, ClipboardID id,
                                  std::uint32_t sequence, IEventQueue* events,
                                  const EventTarget* event_target)
{
    // send first message (data size)
    ClipboardChunk size_message = ClipboardChunk::start(id, sequence, size);

    events->add_event(EventType::CLIPBOARD_SENDING, event_target,
                      create_event_data<ClipboardChunk>(size_message));

    // send clipboard chunk with a fixed size
    size_t sentLength = 0;
    size_t chunkSize = clipboard_chunk_size();

    while (true) {
        events->add_event(EventType::FILE_KEEPALIVE, event_target);

        // make sure we don't read too much from the mock data.
        if (sentLength + chunkSize > size) {
            chunkSize = size - sentLength;
        }

        std::string chunk(data.substr(sentLength, chunkSize).c_str(), chunkSize);
        ClipboardChunk data_chunk = ClipboardChunk::data(id, sequence, chunk);

        events->add_event(EventType::CLIPBOARD_SENDING, event_target,
                          create_event_data<ClipboardChunk>(data_chunk));

        sentLength += chunkSize;
        if (sentLength == size) {
            break;
        }
    }

    // send last message
    ClipboardChunk end = ClipboardChunk::end(id, sequence);

    events->add_event(EventType::CLIPBOARD_SENDING, event_target,
                      create_event_data<ClipboardChunk>(end));

    LOG_DEBUG("sent clipboard size=%zd", sentLength);
}

void
StreamChunker::interruptFile()
{
    if (s_isChunkingFile) {
        s_interruptFile = true;
        LOG_INFO("previous dragged file has become invalid");
    }
}

} // namespace inputleap
