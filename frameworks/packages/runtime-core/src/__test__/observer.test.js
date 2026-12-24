/*
 * Copyright (c) 2023 Huawei Device Co., Ltd.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
import ViewModel from '..';

describe('Observer Snapshot Fix', () => {
  test('01_unsubscribed_observer_not_resurrected', () => {
    let bCalls = 0;
    let observerB = null;
    const vm = new ViewModel({ data: { x: 1 } });

    // A's callback unsubscribes B during notify
    vm.$watch(() => vm.x, () => {
      if (observerB) {
        observerB.unsubscribe();
      }
    });

    // B watches the same property
    observerB = vm.$watch(() => vm.x, () => {
      bCalls++;
    });

    // First change: A's callback unsubscribes B.
    // With the has() check, B should be skipped in the snapshot
    // (Set.forEach would have skipped deleted entries too).
    vm.x = 2;
    expect(bCalls).toBe(0); // B was not called -- unsubscribed before loop reached it

    // Second change: B must NOT have been resurrected by the first round
    vm.x = 3;
    expect(bCalls).toBe(0); // B is permanently detached
  });

  test('02_no_infinite_loop_on_re_subscribe', () => {
    const vm = new ViewModel({ data: { x: 1, y: 1 } });

    // Observers whose _get() re-subscribes them on every update
    // (this is the normal ViewModel pattern)
    vm.$watch(() => vm.x, () => {
      // callback reads y, creating a cross-dependency
      vm.y; // eslint-disable-line no-unused-expressions
    });
    vm.$watch(() => vm.y, () => {
      // callback reads x, creating a cycle
      vm.x; // eslint-disable-line no-unused-expressions
    });

    // With old Set.forEach: notify('x') -> A update -> re-subscribe ->
    // forEach revisits A -> infinite loop.
    // With snapshot + has() check: no revisiting, terminates.
    vm.x = 2;
    expect(vm.x).toBe(2); // reached here = no infinite loop
    vm.y = 2;
    expect(vm.y).toBe(2);
  });

  test('03_normal_update_still_works', () => {
    const vm = new ViewModel({ data: { x: 1 } });
    let callCount = 0;
    let lastNewValue = 0;

    vm.$watch(() => vm.x, (newValue) => {
      callCount++;
      lastNewValue = newValue;
    });

    vm.x = 10;
    expect(callCount).toBe(1);
    expect(lastNewValue).toBe(10);

    vm.x = 20;
    expect(callCount).toBe(2);
    expect(lastNewValue).toBe(20);
  });

  test('04_notify_with_exception_restores_cursor', () => {
    const vm = new ViewModel({ data: { x: 1 } });
    let hasThrown = false;

    vm.$watch(() => vm.x, () => {
      if (!hasThrown) {
        hasThrown = true;
        throw new Error('callback error');
      }
    });

    // The finally block should restore the scratch cursor
    // even when an update throws
    try {
      vm.x = 2;
    } catch (e) {
      // expected
    }

    // After the exception, a new observer should still work
    // (scratch cursor was restored, array is clean)
    let callCount = 0;
    vm.$watch(() => vm.x, () => {
      callCount++;
    });
    vm.x = 3;
    expect(callCount).toBe(1);
  });
});
