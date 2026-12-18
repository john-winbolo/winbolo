/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

// ios_store.swift
//
// The App Store side of the Supporter item, on StoreKit 2: loading the
// product and its price, reading ownership from the verified current
// entitlements, buying, restoring (AppStore.sync), and handing over the
// signed transaction (its JWS) as the proof WinBolo.net checks a claim
// against. A listener on Transaction.updates, started at launch, picks up
// what arrives outside a purchase this app started: an Ask to Buy approval,
// a purchase made on another device, a refund.
//
// C reaches this through the winbolo_store_* functions at the end of the
// file, which src/store/store_apple.c builds store.h on. Those are called on
// the main thread; the StoreKit work runs in tasks on other threads. Every
// field the two share is read and written with SupporterStore's lock held.
//
// Only Foundation and StoreKit are used, no UIKit, so the same file can
// serve a Mac App Store build.

import Foundation
import StoreKit

/// The Supporter item's product identifier. It must match the
/// non-consumable product created for the app in App Store Connect.
let supporterProductID = "com.winbolo.ios.supporter"

/// The values of StoreStatus in src/store/store.h.
private enum StatusValue {
    static let idle: Int32 = 0
    static let inProgress: Int32 = 1
    static let succeeded: Int32 = 2
    static let failed: Int32 = 3
    static let cancelled: Int32 = 4
}

/// The values of StoreOp in src/store/store.h.
private enum OpValue {
    static let none: Int32 = 0
    static let purchase: Int32 = 1
    static let restore: Int32 = 2
}

/// The values of StoreProofState in src/store/store.h.
private enum ProofValue {
    static let none: Int32 = 0
    static let pending: Int32 = 1
    static let ready: Int32 = 2
}

/// A product load that failed (no network at launch, say) is tried again
/// after this many seconds.
private let productRetrySeconds: TimeInterval = 30

/// Copies a string into a C buffer of size bytes with its NUL. Returns false,
/// leaving an empty string when there is room for one, if it does not fit.
private func copyToCBuffer(_ text: String,
                           _ out: UnsafeMutablePointer<CChar>?,
                           _ size: Int32) -> Bool {
    guard let out = out, size > 0 else { return false }
    out[0] = 0
    let bytes = Array(text.utf8)
    guard bytes.count < Int(size) else { return false }
    for (i, byte) in bytes.enumerated() {
        out[i] = CChar(bitPattern: byte)
    }
    out[bytes.count] = 0
    return true
}

/// Shared between the main thread and StoreKit tasks; every field is behind
/// lock, hence the unchecked Sendable.
final class SupporterStore: @unchecked Sendable {
    static let shared = SupporterStore()

    private let lock = NSLock()

    // Read and written only with lock held.
    private var started = false
    private var product: Product?
    private var priceText: String?
    private var canMakePayments = false
    private var productLoading = false
    private var productLoadAttempt: Date?
    private var owned = false
    private var ownedSequence = 0         // bumped as each ownership read starts
    private var ownedAppliedSequence = 0  // the newest read applied so far
    private var status = StatusValue.idle
    private var op = OpValue.none
    private var proofState = ProofValue.none
    private var proof = ""
    private var proofRequest = 0

    private init() {}

    private func locked<T>(_ body: () -> T) -> T {
        lock.lock()
        defer { lock.unlock() }
        return body()
    }

    // MARK: Main-thread calls (through the C functions below)

    /// Starts the transaction listener and the first product and ownership
    /// reads. Only the first call does anything.
    func start() {
        let first: Bool = locked {
            if started { return false }
            started = true
            productLoading = true
            return true
        }
        if !first { return }

        Task.detached(priority: .utility) {
            for await update in Transaction.updates {
                await SupporterStore.shared.apply(update)
            }
        }
        Task.detached(priority: .utility) {
            await SupporterStore.shared.loadProduct()
            await SupporterStore.shared.refreshOwned()
        }
    }

    /// Once a frame: loads the product again if the last load found
    /// nothing and a while has passed.
    func update() {
        let reload: Bool = locked {
            guard started, product == nil, !productLoading else { return false }
            if let last = productLoadAttempt,
               Date().timeIntervalSince(last) < productRetrySeconds {
                return false
            }
            productLoading = true
            return true
        }
        if reload {
            Task.detached(priority: .utility) {
                await SupporterStore.shared.loadProduct()
            }
        }
    }

    func isOwned() -> Bool {
        return locked { owned }
    }

    func canBuy() -> Bool {
        return locked { product != nil && canMakePayments }
    }

    func copyPrice(_ out: UnsafeMutablePointer<CChar>?, _ size: Int32) -> Bool {
        let text: String? = locked { priceText }
        guard let price = text, !price.isEmpty else {
            if let out = out, size > 0 { out[0] = 0 }
            return false
        }
        return copyToCBuffer(price, out, size)
    }

    func beginPurchase() -> Bool {
        let chosen: Product? = locked {
            guard status != StatusValue.inProgress, canMakePayments,
                  let loaded = product else { return nil }
            status = StatusValue.inProgress
            op = OpValue.purchase
            return loaded
        }
        guard let toBuy = chosen else { return false }
        Task.detached(priority: .userInitiated) {
            await SupporterStore.shared.purchase(toBuy)
        }
        return true
    }

    func beginRestore() -> Bool {
        let begun: Bool = locked {
            guard status != StatusValue.inProgress else { return false }
            status = StatusValue.inProgress
            op = OpValue.restore
            return true
        }
        if begun {
            Task.detached(priority: .userInitiated) {
                await SupporterStore.shared.restore()
            }
        }
        return begun
    }

    func currentStatus() -> Int32 {
        return locked { status }
    }

    func currentOp() -> Int32 {
        return locked { op }
    }

    func clearStatus() {
        locked {
            if status != StatusValue.inProgress {
                status = StatusValue.idle
                op = OpValue.none
            }
        }
    }

    func requestProof() -> Bool {
        let request: Int? = locked {
            proofRequest += 1
            proof = ""
            guard owned else {
                proofState = ProofValue.none
                return nil
            }
            proofState = ProofValue.pending
            return proofRequest
        }
        guard let id = request else { return false }
        Task.detached(priority: .utility) {
            await SupporterStore.shared.fetchProof(id)
        }
        return true
    }

    func pollProof(_ out: UnsafeMutablePointer<CChar>?, _ size: Int32) -> Int32 {
        if let out = out, size > 0 { out[0] = 0 }
        let taken: (state: Int32, text: String) = locked {
            let state = proofState
            let text = proof
            if state == ProofValue.ready {
                proofState = ProofValue.none
                proof = ""
            }
            return (state, text)
        }
        if taken.state != ProofValue.ready { return taken.state }
        return copyToCBuffer(taken.text, out, size) ? ProofValue.ready
                                                     : ProofValue.none
    }

    // MARK: StoreKit work (in tasks, off the main thread)

    private func loadProduct() async {
        var loaded: Product?
        do {
            let products = try await Product.products(for: [supporterProductID])
            loaded = products.first(where: { $0.id == supporterProductID })
        } catch {
            loaded = nil
        }
        let payments = await AppStore.canMakePayments
        let now = Date()
        locked {
            productLoading = false
            productLoadAttempt = now
            canMakePayments = payments
            if let found = loaded {
                product = found
                priceText = found.displayPrice
            }
        }
    }

    /// The signed form of the verified, unrevoked Supporter entitlement, or
    /// nil when there is none.
    private func supporterEntitlementJWS() async -> String? {
        for await result in Transaction.currentEntitlements {
            guard case .verified(let transaction) = result else { continue }
            if transaction.productID == supporterProductID &&
                transaction.revocationDate == nil {
                return result.jwsRepresentation
            }
        }
        return nil
    }

    /// Reads ownership from the current entitlements and stores it. A read
    /// that finishes after a newer one has been applied is dropped.
    @discardableResult
    private func refreshOwned() async -> Bool {
        let sequence: Int = locked {
            ownedSequence += 1
            return ownedSequence
        }
        let nowOwned = (await supporterEntitlementJWS()) != nil
        locked {
            if sequence > ownedAppliedSequence {
                ownedAppliedSequence = sequence
                owned = nowOwned
            }
        }
        return nowOwned
    }

    /// Marks the item owned from a verified purchase, ahead of any
    /// ownership read already under way.
    private func markOwned() {
        locked {
            ownedSequence += 1
            ownedAppliedSequence = ownedSequence
            owned = true
        }
    }

    /// One transaction from Transaction.updates.
    private func apply(_ result: VerificationResult<Transaction>) async {
        if case .verified(let transaction) = result,
           transaction.productID == supporterProductID {
            // A non-consumable's entitlement stays after it is finished.
            await transaction.finish()
        }
        await refreshOwned()
    }

    private func purchase(_ toBuy: Product) async {
        var outcome = StatusValue.failed
        do {
            let result = try await toBuy.purchase()
            switch result {
            case .success(let verification):
                if case .verified(let transaction) = verification {
                    await transaction.finish()
                    if transaction.productID == supporterProductID &&
                        transaction.revocationDate == nil {
                        markOwned()
                        outcome = StatusValue.succeeded
                    }
                }
            case .pending:
                // Ask to Buy, or a payment waiting on the buyer: nothing
                // has failed. An approval arrives through Transaction.updates
                // and shows as the item turning up owned.
                outcome = StatusValue.idle
            case .userCancelled:
                outcome = StatusValue.cancelled
            @unknown default:
                outcome = StatusValue.failed
            }
        } catch StoreKitError.userCancelled {
            outcome = StatusValue.cancelled
        } catch {
            outcome = StatusValue.failed
        }
        let finished = outcome
        locked {
            status = finished
            if finished == StatusValue.idle {
                op = OpValue.none
            }
        }
    }

    private func restore() async {
        var outcome = StatusValue.failed
        do {
            try await AppStore.sync()
            let nowOwned = await refreshOwned()
            outcome = nowOwned ? StatusValue.succeeded : StatusValue.failed
        } catch StoreKitError.userCancelled {
            outcome = StatusValue.cancelled
        } catch {
            outcome = StatusValue.failed
        }
        let finished = outcome
        locked { status = finished }
    }

    private func fetchProof(_ id: Int) async {
        let jws = await supporterEntitlementJWS()
        locked {
            guard id == proofRequest, proofState == ProofValue.pending else {
                return
            }
            if let signed = jws, !signed.isEmpty {
                proof = signed
                proofState = ProofValue.ready
            } else {
                proofState = ProofValue.none
            }
        }
    }
}

// MARK: C entry points (declared in src/store/store_apple.c)

@_cdecl("winbolo_store_start")
public func winbolo_store_start() {
    SupporterStore.shared.start()
}

@_cdecl("winbolo_store_update")
public func winbolo_store_update() {
    SupporterStore.shared.update()
}

@_cdecl("winbolo_store_owned")
public func winbolo_store_owned() -> Bool {
    return SupporterStore.shared.isOwned()
}

@_cdecl("winbolo_store_can_buy")
public func winbolo_store_can_buy() -> Bool {
    return SupporterStore.shared.canBuy()
}

@_cdecl("winbolo_store_copy_price")
public func winbolo_store_copy_price(_ out: UnsafeMutablePointer<CChar>?,
                                     _ size: Int32) -> Bool {
    return SupporterStore.shared.copyPrice(out, size)
}

@_cdecl("winbolo_store_begin_purchase")
public func winbolo_store_begin_purchase() -> Bool {
    return SupporterStore.shared.beginPurchase()
}

@_cdecl("winbolo_store_begin_restore")
public func winbolo_store_begin_restore() -> Bool {
    return SupporterStore.shared.beginRestore()
}

@_cdecl("winbolo_store_status")
public func winbolo_store_status() -> Int32 {
    return SupporterStore.shared.currentStatus()
}

@_cdecl("winbolo_store_status_op")
public func winbolo_store_status_op() -> Int32 {
    return SupporterStore.shared.currentOp()
}

@_cdecl("winbolo_store_clear_status")
public func winbolo_store_clear_status() {
    SupporterStore.shared.clearStatus()
}

@_cdecl("winbolo_store_request_proof")
public func winbolo_store_request_proof() -> Bool {
    return SupporterStore.shared.requestProof()
}

@_cdecl("winbolo_store_poll_proof")
public func winbolo_store_poll_proof(_ out: UnsafeMutablePointer<CChar>?,
                                     _ size: Int32) -> Int32 {
    return SupporterStore.shared.pollProof(out, size)
}
