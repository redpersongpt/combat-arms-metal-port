/*
 * sys/mac/ltthread.h - macOS (pthreads) version of kernel/src/sys/win/ltthread.h, selected by the
 * patched systhread.h. Same classes and members as the Win32 header.
 *
 * Differences that cannot be emulated with pthreads:
 *   - CSysThread::Sleep() only suspends when called by the thread itself (Win32 SuspendThread
 *     could suspend another thread; nothing in the client build does that).
 *   - CSysThread::Term() from another thread cannot kill the thread (no TerminateThread); it
 *     waits for the thread to finish if `blocking` (the only user, LThread, stops its thread
 *     through its stop event first).
 */
#ifndef __LTTHREAD_H__
#define __LTTHREAD_H__

#ifndef __STDLTERROR_H__
#include "stdlterror.h"
#endif

#ifndef __ITHREAD_H__
#include "ithread.h"
#endif

#include <pthread.h>

#define THREAD_STACK_SIZE 65536 // 64K thread stacks (raised to the pthread minimum if needed)

// Mutex-like synchronization (recursive, like a Win32 mutex)
class CSysSyncVar : public ISyncVar {
public:
    CSysSyncVar();
    ~CSysSyncVar();
    ESyncResult Begin();
    ESyncResult End();
    ESyncResult Wait();
protected:
    pthread_mutex_t m_Mutex;
};

// Critical section
class CSysSerialVar : public ISerialVar {
public:
    CSysSerialVar();
    ~CSysSerialVar();
    ESyncResult Lock();
    ESyncResult Unlock();
protected:
    pthread_mutex_t m_Mutex; // recursive, like a CRITICAL_SECTION
};

// Auto-reset event combined with a lock (pthread_cond_timedwait semantics)
class CSysEventVar : public IEventVar {
public:
    CSysEventVar();
    ~CSysEventVar();
    ESyncResult Signal();
    ESyncResult WaitFor(uint32 timeout_ms = 0xFFFFFFFF);
    ESyncResult Lock() { return m_Mutex.Lock(); }
    ESyncResult Unlock() { return m_Mutex.Unlock(); }
protected:
    CSysSerialVar   m_Mutex;
    pthread_mutex_t m_EventLock;
    pthread_cond_t  m_EventCond;
    bool            m_bSignaled;
};

class CSysThread : public IThread {
public:
    CSysThread();
    virtual ~CSysThread();
    virtual ESTDLTResults Run(EThreadPriority pri = ThreadNormal);
    virtual ESTDLTResults Wakeup();
    virtual ESTDLTResults Term(bool blocking = true);
    virtual void          WaitForTerm();

protected:
    bool    IsInThisThread() const;
    bool    IsThreadActive() const;

    static  void *ThreadLaunch(void *pWhichThread);
    virtual void           ThreadRun() = 0;
    virtual ESTDLTResults  ThreadInit();
    virtual ESTDLTResults  ThreadTerm();
    virtual void           Sleep();

private:
    CSysSerialVar   m_Lock;          // protects the fields below
    pthread_mutex_t m_StateLock;
    pthread_cond_t  m_StateCond;
    int             m_LocalWakeup;
    bool            m_bSuspended;
    bool            m_bStarted;      // pthread created
    bool            m_bFinished;     // ThreadLaunch returned
    bool            m_bJoined;
    pthread_t       m_Thread;
};

#endif  // __LTTHREAD_H__
