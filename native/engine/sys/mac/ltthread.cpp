// sys/mac/ltthread.cpp - pthread implementation of the classes in sys/mac/ltthread.h.
#include "bdefs.h"
#include "stdlterror.h"
#include "ithread.h"
#include "ltthread.h"

#include <errno.h>
#include <limits.h>
#include <sys/time.h>

static void init_recursive(pthread_mutex_t *m)
{
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(m, &a);
    pthread_mutexattr_destroy(&a);
}

// ---- CSysSyncVar -------------------------------------------------------------------------
CSysSyncVar::CSysSyncVar() { init_recursive(&m_Mutex); }
CSysSyncVar::~CSysSyncVar() { pthread_mutex_destroy(&m_Mutex); }
ESyncResult CSysSyncVar::Begin() { return pthread_mutex_lock(&m_Mutex) == 0 ? SYNC_OK : SYNC_ERROR; }
ESyncResult CSysSyncVar::End() { return pthread_mutex_unlock(&m_Mutex) == 0 ? SYNC_OK : SYNC_ERROR; }
ESyncResult CSysSyncVar::Wait()
{
    if (pthread_mutex_lock(&m_Mutex) != 0) return SYNC_ERROR;
    return pthread_mutex_unlock(&m_Mutex) == 0 ? SYNC_OK : SYNC_ERROR;
}

// ---- CSysSerialVar -----------------------------------------------------------------------
CSysSerialVar::CSysSerialVar() { init_recursive(&m_Mutex); }
CSysSerialVar::~CSysSerialVar() { pthread_mutex_destroy(&m_Mutex); }
ESyncResult CSysSerialVar::Lock() { pthread_mutex_lock(&m_Mutex); return SYNC_OK; }
ESyncResult CSysSerialVar::Unlock() { pthread_mutex_unlock(&m_Mutex); return SYNC_OK; }

// ---- CSysEventVar ------------------------------------------------------------------------
CSysEventVar::CSysEventVar() : m_bSignaled(false)
{
    pthread_mutex_init(&m_EventLock, NULL);
    pthread_cond_init(&m_EventCond, NULL);
}
CSysEventVar::~CSysEventVar()
{
    pthread_cond_destroy(&m_EventCond);
    pthread_mutex_destroy(&m_EventLock);
}
ESyncResult CSysEventVar::Signal()
{
    pthread_mutex_lock(&m_EventLock);
    m_bSignaled = true;
    pthread_cond_signal(&m_EventCond);
    pthread_mutex_unlock(&m_EventLock);
    return SYNC_OK;
}
ESyncResult CSysEventVar::WaitFor(uint32 timeout_ms)
{
    m_Mutex.Unlock();
    pthread_mutex_lock(&m_EventLock);
    struct timespec dl;
    if (timeout_ms != 0xFFFFFFFF) {
        struct timeval now;
        gettimeofday(&now, NULL);
        uint64_t ns = (uint64_t)now.tv_usec * 1000ull + (uint64_t)timeout_ms * 1000000ull;
        dl.tv_sec = now.tv_sec + (time_t)(ns / 1000000000ull);
        dl.tv_nsec = (long)(ns % 1000000000ull);
    }
    int rc = 0;
    while (!m_bSignaled && rc != ETIMEDOUT)
        rc = (timeout_ms == 0xFFFFFFFF) ? pthread_cond_wait(&m_EventCond, &m_EventLock)
                                        : pthread_cond_timedwait(&m_EventCond, &m_EventLock, &dl);
    bool ok = m_bSignaled;
    m_bSignaled = false; // auto-reset
    pthread_mutex_unlock(&m_EventLock);
    m_Mutex.Lock(); // locked on success and on timeout, like pthread_cond_timedwait
    return ok ? SYNC_OK : SYNC_TIMEOUT;
}

// ---- CSysThread --------------------------------------------------------------------------
CSysThread::CSysThread()
  : m_LocalWakeup(0), m_bSuspended(false), m_bStarted(false), m_bFinished(false), m_bJoined(false),
    m_Thread()
{
    pthread_mutex_init(&m_StateLock, NULL);
    pthread_cond_init(&m_StateCond, NULL);
}

CSysThread::~CSysThread()
{
    if (m_bStarted && !m_bJoined && !IsInThisThread())
        pthread_detach(m_Thread);
    pthread_cond_destroy(&m_StateCond);
    pthread_mutex_destroy(&m_StateLock);
}

ESTDLTResults CSysThread::Run(EThreadPriority pri)
{
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    size_t stack = THREAD_STACK_SIZE < PTHREAD_STACK_MIN ? PTHREAD_STACK_MIN : THREAD_STACK_SIZE;
    // 64K was enough for 32-bit x86; LP64 frames are larger, so give the threads some headroom.
    if (stack < 512 * 1024) stack = 512 * 1024;
    pthread_attr_setstacksize(&attr, stack);
    if (pri != ThreadNormal) {
        struct sched_param sp;
        int policy = SCHED_OTHER;
        pthread_attr_getschedparam(&attr, &sp);
        int lo = sched_get_priority_min(policy), hi = sched_get_priority_max(policy);
        int mid = (lo + hi) / 2, step = (hi - lo) / 8;
        sp.sched_priority = mid + ((int)pri - (int)ThreadNormal) * step;
        pthread_attr_setschedparam(&attr, &sp);
    }
    pthread_mutex_lock(&m_StateLock);
    m_bFinished = false;
    m_bJoined = false;
    int rc = pthread_create(&m_Thread, &attr, &CSysThread::ThreadLaunch, this);
    m_bStarted = (rc == 0);
    pthread_mutex_unlock(&m_StateLock);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        CRITICAL_ERROR("CSysThread::Run", "Can't create thread\n");
        return STDLT_ERROR;
    }
    return STDLT_OK;
}

ESTDLTResults CSysThread::Wakeup()
{
    pthread_mutex_lock(&m_StateLock);
    if (IsInThisThread())
        m_LocalWakeup++;
    else {
        m_bSuspended = false;
        pthread_cond_broadcast(&m_StateCond);
    }
    pthread_mutex_unlock(&m_StateLock);
    return STDLT_OK;
}

void CSysThread::Sleep()
{
    pthread_mutex_lock(&m_StateLock);
    if (m_LocalWakeup > 0)
        m_LocalWakeup--;
    else if (IsInThisThread()) {
        m_bSuspended = true;
        while (m_bSuspended) pthread_cond_wait(&m_StateCond, &m_StateLock);
    }
    // else: suspending another thread is not possible with pthreads (see header)
    pthread_mutex_unlock(&m_StateLock);
}

ESTDLTResults CSysThread::Term(bool blocking)
{
    if (!m_bStarted) return STDLT_OK;
    if (IsInThisThread()) {
        pthread_mutex_lock(&m_StateLock);
        m_bFinished = true;
        pthread_cond_broadcast(&m_StateCond);
        pthread_mutex_unlock(&m_StateLock);
        pthread_exit(NULL);
    }
    if (blocking) WaitForTerm();
    return STDLT_OK;
}

void CSysThread::WaitForTerm()
{
    if (!m_bStarted || IsInThisThread()) return;
    pthread_mutex_lock(&m_StateLock);
    bool join = !m_bJoined;
    m_bJoined = true;
    pthread_mutex_unlock(&m_StateLock);
    if (join) pthread_join(m_Thread, NULL);
}

void *CSysThread::ThreadLaunch(void *pWhichThread)
{
    CSysThread *t = (CSysThread *)pWhichThread;
    t->ThreadInit();
    t->ThreadRun();
    t->ThreadTerm();
    pthread_mutex_lock(&t->m_StateLock);
    t->m_bFinished = true;
    pthread_cond_broadcast(&t->m_StateCond);
    pthread_mutex_unlock(&t->m_StateLock);
    return NULL;
}

ESTDLTResults CSysThread::ThreadInit() { return STDLT_OK; }
ESTDLTResults CSysThread::ThreadTerm() { return STDLT_OK; }

bool CSysThread::IsInThisThread() const
{
    return m_bStarted && pthread_equal(m_Thread, pthread_self());
}

bool CSysThread::IsThreadActive() const
{
    return m_bStarted && !m_bFinished;
}
