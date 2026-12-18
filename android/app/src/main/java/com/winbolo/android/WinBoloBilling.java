/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

package com.winbolo.android;

import android.app.Activity;
import android.content.Context;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import com.android.billingclient.api.AcknowledgePurchaseParams;
import com.android.billingclient.api.BillingClient;
import com.android.billingclient.api.BillingClientStateListener;
import com.android.billingclient.api.BillingFlowParams;
import com.android.billingclient.api.BillingResult;
import com.android.billingclient.api.PendingPurchasesParams;
import com.android.billingclient.api.ProductDetails;
import com.android.billingclient.api.Purchase;
import com.android.billingclient.api.QueryProductDetailsParams;
import com.android.billingclient.api.QueryPurchasesParams;
import org.libsdl.app.SDL;

import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/**
 * The Google Play side of the Supporter item, on the Play Billing Library:
 * the connection to Play, the product and its price, ownership read from the
 * purchases Play reports, buying, and the purchase token WinBolo.net checks
 * a claim against. The item is a one-time product that is bought once and
 * kept, so a purchase is acknowledged and never consumed.
 *
 * Native code (src/store/store_google.c, which builds src/store/store.h on
 * the static methods below) calls in on the game's thread and reads the
 * state once a frame. Every call to the BillingClient is made on the
 * Android main thread, and Play answers on threads of its own choosing;
 * every field the threads share is read and written with LOCK held.
 */
public final class WinBoloBilling {
    private static final String TAG = "WinBoloBilling";

    /** The Supporter item's product identifier. It must match the one-time
        product created for the app in Play Console. */
    private static final String SUPPORTER_PRODUCT_ID = "supporter";

    /* The values of StoreStatus in src/store/store.h. */
    private static final int STATUS_IDLE        = 0;
    private static final int STATUS_IN_PROGRESS = 1;
    private static final int STATUS_SUCCEEDED   = 2;
    private static final int STATUS_FAILED      = 3;
    private static final int STATUS_CANCELLED   = 4;

    /* The values of StoreOp in src/store/store.h. */
    private static final int OP_NONE     = 0;
    private static final int OP_PURCHASE = 1;
    private static final int OP_RESTORE  = 2;

    /* How state() packs its answer; store_google.c unpacks it with the same
       figures. The price serial rises each time the price text changes, so
       the native side fetches the text only then. */
    private static final int STATE_OWNED         = 1;
    private static final int STATE_CAN_BUY       = 2;
    private static final int STATE_STATUS_SHIFT  = 4;
    private static final int STATE_OP_SHIFT      = 8;
    private static final int STATE_SERIAL_SHIFT  = 16;
    private static final int STATE_SERIAL_MASK   = 0x7fff;

    /* What a list of purchases holds for the Supporter product. */
    private static final int FOUND_NOTHING   = 0;
    private static final int FOUND_PENDING   = 1;
    private static final int FOUND_PURCHASED = 2;

    /* A connection that failed or dropped is tried again after the first
       delay, which doubles on each failure up to the longest. */
    private static final long RECONNECT_FIRST_MS = 2000;
    private static final long RECONNECT_MAX_MS   = 5 * 60 * 1000;

    /* A product read that found nothing (no network, say) is tried again
       after this long. */
    private static final long PRODUCT_RETRY_MS = 30 * 1000;

    private static final Object LOCK = new Object();
    private static final Handler sMain = new Handler(Looper.getMainLooper());

    /* Read and written only with LOCK held. */
    private static boolean sStarted = false;
    private static boolean sReady = false;          // connected to Play
    private static ProductDetails sProduct = null;
    private static String sOfferToken = null;       // of the offer whose price is shown
    private static String sPrice = null;
    private static int sPriceSerial = 0;
    private static boolean sOwned = false;
    private static String sToken = null;            // the owned purchase's token
    private static int sOwnedSequence = 0;          // bumped as each ownership read starts
    private static int sStatus = STATUS_IDLE;
    private static int sOp = OP_NONE;
    private static final Set<String> sAcknowledging = new HashSet<>();

    /* Used only on the main thread. */
    private static BillingClient sClient = null;
    private static boolean sConnecting = false;
    private static long sReconnectMs = RECONNECT_FIRST_MS;

    private static final Runnable sReconnect = WinBoloBilling::connect;
    private static final Runnable sProductRetry = WinBoloBilling::queryProduct;

    private WinBoloBilling() {}

    // ---- Called from native code on the game's thread ----

    /** Creates the billing client and starts connecting. Only the first call
        does anything. False without a context. */
    public static boolean start() {
        Context context = SDL.getContext();
        if (context == null) {
            Log.w(TAG, "No context; the store stays unavailable");
            return false;
        }
        synchronized (LOCK) {
            if (sStarted) {
                return true;
            }
            sStarted = true;
        }
        final Context app = context.getApplicationContext();
        sMain.post(() -> {
            /* Pending purchases on: a payment that completes later (cash at
               a shop, say) arrives as PENDING and then as PURCHASED. */
            sClient = BillingClient.newBuilder(app)
                .setListener(WinBoloBilling::onPurchasesUpdated)
                .enablePendingPurchases(
                    PendingPurchasesParams.newBuilder().enableOneTimeProducts().build())
                .build();
            connect();
        });
        return true;
    }

    /** Owned, can buy, the status, the operation and the price serial in
        one int (see the STATE_ constants). */
    public static int state() {
        synchronized (LOCK) {
            int state = (sStatus << STATE_STATUS_SHIFT) | (sOp << STATE_OP_SHIFT)
                | ((sPriceSerial & STATE_SERIAL_MASK) << STATE_SERIAL_SHIFT);
            if (sOwned) {
                state |= STATE_OWNED;
            }
            if (sReady && sProduct != null) {
                state |= STATE_CAN_BUY;
            }
            return state;
        }
    }

    /** The product's price as Play formats it for the player's region, or
        null before the product has been read. */
    public static String price() {
        synchronized (LOCK) {
            return sPrice;
        }
    }

    /** The owned purchase's token, or null when the item is not owned. */
    public static String token() {
        synchronized (LOCK) {
            return sOwned ? sToken : null;
        }
    }

    /** Starts Play's purchase screen for the Supporter item. False, with
        nothing started, when Play is not connected, the product has not
        been read, or an operation is already in progress. */
    public static boolean beginPurchase() {
        final ProductDetails product;
        final String offerToken;
        synchronized (LOCK) {
            if (sStatus == STATUS_IN_PROGRESS || !sReady || sProduct == null) {
                return false;
            }
            sStatus = STATUS_IN_PROGRESS;
            sOp = OP_PURCHASE;
            product = sProduct;
            offerToken = sOfferToken;
        }
        sMain.post(() -> launchPurchase(product, offerToken));
        return true;
    }

    /** Asks Play again which purchases this user holds. False, with nothing
        started, before start() or while an operation is in progress. */
    public static boolean beginRestore() {
        synchronized (LOCK) {
            if (!sStarted || sStatus == STATUS_IN_PROGRESS) {
                return false;
            }
            sStatus = STATUS_IN_PROGRESS;
            sOp = OP_RESTORE;
        }
        sMain.post(() -> queryPurchases(OP_RESTORE));
        return true;
    }

    /** Back to idle once a finished outcome has been shown. */
    public static void clearStatus() {
        synchronized (LOCK) {
            if (sStatus != STATUS_IN_PROGRESS) {
                sStatus = STATUS_IDLE;
                sOp = OP_NONE;
            }
        }
    }

    // ---- Called by the activity on the main thread ----

    /** The game is back in front: a purchase made, approved or refunded
        while it was away shows up in a fresh read. */
    public static void onForeground() {
        boolean haveProduct;
        synchronized (LOCK) {
            if (!sStarted) {
                return;
            }
            haveProduct = (sProduct != null);
        }
        if (sClient == null) {
            return; /* start()'s own post has not run yet; it connects */
        }
        if (!sClient.isReady()) {
            /* Not waiting out the rest of a long delay. */
            sMain.removeCallbacks(sReconnect);
            connect();
            return;
        }
        if (!haveProduct) {
            queryProduct();
        }
        queryPurchases(OP_NONE);
    }

    // ---- Main thread: the connection ----

    private static void connect() {
        if (sClient == null || sConnecting || sClient.isReady()) {
            return;
        }
        sConnecting = true;
        try {
            sClient.startConnection(new BillingClientStateListener() {
                @Override
                public void onBillingSetupFinished(BillingResult result) {
                    sMain.post(() -> setupFinished(result));
                }

                @Override
                public void onBillingServiceDisconnected() {
                    sMain.post(WinBoloBilling::disconnected);
                }
            });
        } catch (RuntimeException e) {
            Log.w(TAG, "Could not start the connection to Play: " + e);
            sConnecting = false;
            reconnectLater();
        }
    }

    private static void setupFinished(BillingResult result) {
        sConnecting = false;
        if (result.getResponseCode() != BillingClient.BillingResponseCode.OK) {
            Log.w(TAG, "Play billing setup failed: " + describe(result));
            synchronized (LOCK) {
                sReady = false;
            }
            reconnectLater();
            return;
        }
        Log.i(TAG, "Connected to Play billing");
        sReconnectMs = RECONNECT_FIRST_MS;
        sMain.removeCallbacks(sReconnect);
        synchronized (LOCK) {
            sReady = true;
        }
        queryProduct();
        queryPurchases(OP_NONE);
    }

    private static void disconnected() {
        Log.i(TAG, "Play billing disconnected");
        sConnecting = false;
        synchronized (LOCK) {
            sReady = false;
        }
        reconnectLater();
    }

    private static void reconnectLater() {
        sMain.removeCallbacks(sReconnect);
        sMain.postDelayed(sReconnect, sReconnectMs);
        sReconnectMs = Math.min(sReconnectMs * 2, RECONNECT_MAX_MS);
    }

    // ---- Main thread: the product ----

    private static void queryProduct() {
        sMain.removeCallbacks(sProductRetry);
        if (sClient == null || !sClient.isReady()) {
            return; /* read again when the connection is back */
        }
        QueryProductDetailsParams params = QueryProductDetailsParams.newBuilder()
            .setProductList(Collections.singletonList(
                QueryProductDetailsParams.Product.newBuilder()
                    .setProductId(SUPPORTER_PRODUCT_ID)
                    .setProductType(BillingClient.ProductType.INAPP)
                    .build()))
            .build();
        sClient.queryProductDetailsAsync(params, (result, answer) -> {
            ProductDetails found = null;
            if (result.getResponseCode() == BillingClient.BillingResponseCode.OK
                    && answer != null) {
                for (ProductDetails details : answer.getProductDetailsList()) {
                    if (SUPPORTER_PRODUCT_ID.equals(details.getProductId())) {
                        found = details;
                    }
                }
            }
            ProductDetails.OneTimePurchaseOfferDetails offer =
                (found == null) ? null : found.getOneTimePurchaseOfferDetails();
            if (offer == null) {
                Log.w(TAG, "Product " + SUPPORTER_PRODUCT_ID + " not read: "
                      + describe(result));
                sMain.postDelayed(sProductRetry, PRODUCT_RETRY_MS);
                return;
            }
            String price = offer.getFormattedPrice();
            synchronized (LOCK) {
                sProduct = found;
                sOfferToken = offer.getOfferToken();
                if (price != null && !price.equals(sPrice)) {
                    sPrice = price;
                    sPriceSerial++;
                }
            }
        });
    }

    // ---- Main thread: purchases ----

    /* Reads the purchases Play holds for this user and takes ownership from
       them. op names the operation the answer ends: OP_RESTORE for a
       restore, OP_PURCHASE for a purchase Play answered without saying
       whether the item is now owned, OP_NONE for a plain refresh. */
    private static void queryPurchases(final int op) {
        if (sClient == null || !sClient.isReady()) {
            finishOp(op, STATUS_FAILED);
            connect();
            return;
        }
        final int sequence;
        synchronized (LOCK) {
            sequence = ++sOwnedSequence;
        }
        QueryPurchasesParams params = QueryPurchasesParams.newBuilder()
            .setProductType(BillingClient.ProductType.INAPP)
            .build();
        sClient.queryPurchasesAsync(params, (result, purchases) -> {
            if (result.getResponseCode() != BillingClient.BillingResponseCode.OK) {
                Log.w(TAG, "Purchases not read: " + describe(result));
                finishOp(op, STATUS_FAILED);
                return;
            }
            int found = applyPurchases(purchases, sequence);
            if (found == FOUND_PURCHASED) {
                finishOp(op, STATUS_SUCCEEDED);
            } else if (found == FOUND_PENDING && op == OP_PURCHASE) {
                finishOp(op, STATUS_IDLE);
            } else {
                finishOp(op, STATUS_FAILED);
            }
        });
    }

    /* Takes ownership from a list of purchases and acknowledges a Supporter
       purchase that needs it. Owned means a Supporter purchase in state
       PURCHASED; a PENDING one is not owned yet.

       sequence is the number queryPurchases took for a full read, whose
       list is everything the user holds: it sets ownership either way,
       unless a newer read or a purchase update has been applied since.
       A purchase update passes 0 and its list holds only what changed, so
       it can only turn ownership on. */
    private static int applyPurchases(List<Purchase> purchases, int sequence) {
        int found = FOUND_NOTHING;
        String token = null;
        boolean acknowledge = false;
        if (purchases != null) {
            for (Purchase purchase : purchases) {
                if (!purchase.getProducts().contains(SUPPORTER_PRODUCT_ID)) {
                    continue;
                }
                if (purchase.getPurchaseState() == Purchase.PurchaseState.PURCHASED) {
                    found = FOUND_PURCHASED;
                    token = purchase.getPurchaseToken();
                    acknowledge = !purchase.isAcknowledged();
                    break;
                }
                if (purchase.getPurchaseState() == Purchase.PurchaseState.PENDING) {
                    found = FOUND_PENDING;
                }
            }
        }
        synchronized (LOCK) {
            if (sequence == 0) {
                if (found == FOUND_PURCHASED) {
                    sOwnedSequence++;
                    sOwned = true;
                    sToken = token;
                }
            } else if (sequence == sOwnedSequence) {
                sOwned = (found == FOUND_PURCHASED);
                sToken = token;
            } else if (sOwned) {
                /* Passed over for something newer, which is what counts. */
                found = FOUND_PURCHASED;
            } else if (found == FOUND_PURCHASED) {
                found = FOUND_NOTHING;
            }
            if (acknowledge && !sAcknowledging.add(token)) {
                acknowledge = false; /* already on its way */
            }
        }
        if (acknowledge) {
            final String acknowledged = token;
            sMain.post(() -> acknowledge(acknowledged));
        }
        return found;
    }

    /* Tells Play the purchase has been delivered. Play refunds a purchase
       left unacknowledged for three days, and a player who is not signed in
       to WinBolo.net never reaches the backend that could do it, so it is
       done here as soon as the purchase is seen. One that fails is tried
       again at the next read of the purchases. */
    private static void acknowledge(final String token) {
        if (sClient == null || !sClient.isReady()) {
            synchronized (LOCK) {
                sAcknowledging.remove(token);
            }
            return;
        }
        AcknowledgePurchaseParams params = AcknowledgePurchaseParams.newBuilder()
            .setPurchaseToken(token)
            .build();
        sClient.acknowledgePurchase(params, result -> {
            synchronized (LOCK) {
                sAcknowledging.remove(token);
            }
            if (result.getResponseCode() == BillingClient.BillingResponseCode.OK) {
                Log.i(TAG, "Supporter purchase acknowledged");
            } else {
                Log.w(TAG, "Supporter purchase not acknowledged: " + describe(result));
            }
        });
    }

    private static void launchPurchase(ProductDetails product, String offerToken) {
        Context context = SDL.getContext();
        if (sClient == null || !(context instanceof Activity)) {
            Log.w(TAG, "No activity to show the purchase from");
            finishOp(OP_PURCHASE, STATUS_FAILED);
            return;
        }
        BillingResult result;
        try {
            BillingFlowParams.ProductDetailsParams.Builder item =
                BillingFlowParams.ProductDetailsParams.newBuilder().setProductDetails(product);
            if (offerToken != null && !offerToken.isEmpty()) {
                item.setOfferToken(offerToken);
            }
            BillingFlowParams params = BillingFlowParams.newBuilder()
                .setProductDetailsParamsList(Collections.singletonList(item.build()))
                .build();
            result = sClient.launchBillingFlow((Activity) context, params);
        } catch (RuntimeException e) {
            Log.w(TAG, "Could not show the purchase: " + e);
            finishOp(OP_PURCHASE, STATUS_FAILED);
            return;
        }
        /* OK means the screen is up and the outcome comes through
           onPurchasesUpdated. */
        if (result.getResponseCode() != BillingClient.BillingResponseCode.OK) {
            purchaseAnswered(result, null);
        }
    }

    /* The purchases-updated listener: the outcome of a purchase started
       here, and purchases that arrive on their own (a pending payment
       completing, a purchase made outside the game). */
    private static void onPurchasesUpdated(BillingResult result, List<Purchase> purchases) {
        sMain.post(() -> purchaseAnswered(result, purchases));
    }

    private static void purchaseAnswered(BillingResult result, List<Purchase> purchases) {
        switch (result.getResponseCode()) {
            case BillingClient.BillingResponseCode.OK: {
                int found = applyPurchases(purchases, 0);
                if (found == FOUND_PURCHASED) {
                    finishOp(OP_PURCHASE, STATUS_SUCCEEDED);
                } else if (found == FOUND_PENDING) {
                    /* Waiting on the buyer's payment: nothing has failed.
                       It shows as the item turning up owned later. */
                    finishOp(OP_PURCHASE, STATUS_IDLE);
                } else {
                    queryPurchases(OP_PURCHASE);
                }
                break;
            }
            case BillingClient.BillingResponseCode.USER_CANCELED:
                finishOp(OP_PURCHASE, STATUS_CANCELLED);
                break;
            case BillingClient.BillingResponseCode.ITEM_ALREADY_OWNED:
                /* The read says whether it is owned outright or pending. */
                queryPurchases(OP_PURCHASE);
                break;
            default:
                Log.w(TAG, "Purchase failed: " + describe(result));
                finishOp(OP_PURCHASE, STATUS_FAILED);
                break;
        }
    }

    /* Ends the operation op with status, if op is the one in progress.
       Ending idle also forgets which operation it was. */
    private static void finishOp(int op, int status) {
        if (op == OP_NONE) {
            return;
        }
        synchronized (LOCK) {
            if (sStatus != STATUS_IN_PROGRESS || sOp != op) {
                return;
            }
            sStatus = status;
            if (status == STATUS_IDLE) {
                sOp = OP_NONE;
            }
        }
    }

    private static String describe(BillingResult result) {
        return "code " + result.getResponseCode() + " " + result.getDebugMessage();
    }
}
