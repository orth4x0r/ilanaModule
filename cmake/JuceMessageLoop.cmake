# A third fix to JUCE 8.0.15, applied to its fetched source at configure time
# (idempotent, like JuceChildClip.cmake). Linux only: the file is not built
# elsewhere.
#
# JUCE's Linux message queue ran until it was empty. While the editor's
# animations and repaints post messages faster than they are handled (a slow
# machine, software OpenGL), that never ends: the host's window thread is
# stuck inside the plugin, and everything else on it waits. pluginval's
# "Editor Automation" hung this way on main 826a8bb1 (2026-12-15: in every
# stack taken of a hang the window thread is in this loop), which is probably
# also why it timed out on GitHub's Linux runners.
#
# This is JUCE's own later fix, its commits 51affcc498 (stop after 100 ms) and
# c3797b65ab (one wake-up byte for as long as messages wait). A JUCE version
# with both makes this file unnecessary.
set(_juce_messaging "${juce_SOURCE_DIR}/modules/juce_events/native/juce_Messaging_linux.cpp")
file(READ "${_juce_messaging}" _source)
string(REPLACE "\r\n" "\n" _source "${_source}")
string(FIND "${_source}" "Avoid starving other LinuxEventLoop callbacks" _done)
if(_done EQUAL -1)
    set(_old_1 [==[                                                while (auto msg = popNextMessage (fd))
                                                {
                                                    JUCE_TRY
                                                    {
                                                        msg->messageCallback();
                                                    }
                                                    JUCE_CATCH_EXCEPTION
                                                }
]==])
    set(_new_1 [==[                                                const auto timeout = Time::getMillisecondCounter() + 100;

                                                while (auto msg = popNextMessage (fd))
                                                {
                                                    JUCE_TRY
                                                    {
                                                        msg->messageCallback();
                                                    }
                                                    JUCE_CATCH_EXCEPTION

                                                    // Avoid starving other LinuxEventLoop callbacks
                                                    // such as the XWindowSystem.
                                                    if (Time::getMillisecondCounter() > timeout)
                                                        break;
                                                }
]==])
    set(_old_2 [==[        if (bytesInSocket < maxBytesInSocketQueue)
        {
            bytesInSocket++;
]==])
    set(_new_2 [==[        if (! socketSignalled)
        {
            socketSignalled = true;
]==])
    set(_old_3 [==[    int bytesInSocket = 0;
    static constexpr int maxBytesInSocketQueue = 128;
]==])
    set(_new_3 [==[    bool socketSignalled = false;
]==])
    set(_old_4 [==[        const ScopedLock sl (lock);

        if (bytesInSocket > 0)
        {
            --bytesInSocket;

            ScopedUnlock ul (lock);
            unsigned char x;
            [[maybe_unused]] auto numBytes = read (fd, &x, 1);
        }

        return queue.removeAndReturn (0);
]==])
    set(_new_4 [==[        const ScopedLock sl (lock);
        auto msg = queue.removeAndReturn (0);

        if (queue.isEmpty() && socketSignalled)
        {
            socketSignalled = false;

            ScopedUnlock ul (lock);
            unsigned char x;
            [[maybe_unused]] auto numBytes = read (fd, &x, 1);
        }

        return msg;
]==])
    set(_found TRUE)
    foreach(_part 1 2 3 4)
        string(FIND "${_source}" "${_old_${_part}}" _at)
        if(_at EQUAL -1)
            set(_found FALSE)
        endif()
        string(REPLACE "${_old_${_part}}" "${_new_${_part}}" _source "${_source}")
    endforeach()
    if(_found)
        file(WRITE "${_juce_messaging}" "${_source}")
        message(STATUS "JuceMessageLoop: applied")
    else()
        message(WARNING "JuceMessageLoop: JUCE's Linux message queue has changed; the fix was not applied (see cmake/JuceMessageLoop.cmake)")
    endif()
endif()
