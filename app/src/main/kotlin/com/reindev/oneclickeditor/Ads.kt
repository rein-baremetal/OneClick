package com.reindev.oneclickeditor

import android.app.Activity
import android.content.Context
import android.net.ConnectivityManager
import android.os.SystemClock
import com.google.android.gms.ads.AdError
import com.google.android.gms.ads.AdRequest
import com.google.android.gms.ads.FullScreenContentCallback
import com.google.android.gms.ads.LoadAdError
import com.google.android.gms.ads.MobileAds
import com.google.android.gms.ads.interstitial.InterstitialAd
import com.google.android.gms.ads.interstitial.InterstitialAdLoadCallback
import com.google.android.ump.ConsentInformation
import com.google.android.ump.ConsentRequestParameters
import com.google.android.ump.UserMessagingPlatform
import java.util.concurrent.atomic.AtomicBoolean

/**
 * One interstitial, shown only after the person taps Download or Share, never blocks the
 * action, and at most once per minute. Consent (GDPR) is handled with Google's UMP form.
 */
object Ads {
    private val started = AtomicBoolean(false)
    private var inter: InterstitialAd? = null
    private var loading = false
    private var lastShown = 0L

    fun init(activity: Activity) {
        val ci = UserMessagingPlatform.getConsentInformation(activity)
        val params = ConsentRequestParameters.Builder().build()
        ci.requestConsentInfoUpdate(
            activity, params,
            {
                UserMessagingPlatform.loadAndShowConsentFormIfRequired(activity) {
                    if (ci.canRequestAds()) start(activity)
                }
            },
            { if (ci.canRequestAds()) start(activity) },
        )
        if (ci.canRequestAds()) start(activity)
    }

    private fun start(ctx: Context) {
        if (started.compareAndSet(false, true)) {
            MobileAds.initialize(ctx) { }
            preload(ctx)
        }
    }

    fun preload(ctx: Context) {
        if (!started.get() || loading || inter != null) return
        loading = true
        InterstitialAd.load(
            ctx, BuildConfig.ADMOB_INTERSTITIAL_ID, AdRequest.Builder().build(),
            object : InterstitialAdLoadCallback() {
                override fun onAdLoaded(ad: InterstitialAd) {
                    inter = ad
                    loading = false
                }

                override fun onAdFailedToLoad(error: LoadAdError) {
                    inter = null
                    loading = false
                }
            },
        )
    }

    private fun online(ctx: Context): Boolean {
        val cm = ctx.getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager ?: return false
        @Suppress("DEPRECATION")
        return cm.activeNetworkInfo?.isConnected == true
    }

    /** Runs [action] after the ad (if one is ready), or straight away. */
    fun gate(activity: Activity, action: () -> Unit) {
        val ad = inter
        val now = SystemClock.elapsedRealtime()
        if (ad == null || !online(activity) || (lastShown != 0L && now - lastShown < 60_000)) {
            action()
            preload(activity)
            return
        }
        inter = null
        lastShown = now
        ad.fullScreenContentCallback = object : FullScreenContentCallback() {
            override fun onAdDismissedFullScreenContent() {
                preload(activity)
                action()
            }

            override fun onAdFailedToShowFullScreenContent(error: AdError) {
                preload(activity)
                action()
            }
        }
        ad.show(activity)
    }

    /** True when the person must be able to reopen the consent form (EEA/UK). */
    fun privacyOptionsRequired(activity: Activity): Boolean {
        val ci = UserMessagingPlatform.getConsentInformation(activity)
        return ci.privacyOptionsRequirementStatus ==
            ConsentInformation.PrivacyOptionsRequirementStatus.REQUIRED
    }

    fun showPrivacyOptions(activity: Activity) {
        UserMessagingPlatform.showPrivacyOptionsForm(activity) { }
    }
}
