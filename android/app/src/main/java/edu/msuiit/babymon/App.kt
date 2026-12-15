package edu.msuiit.babymon

import android.app.Application

class App : Application() {
    override fun onCreate() {
        super.onCreate()
        Notifier.createChannels(this)
        Repo.loadCache(this)
    }
}
