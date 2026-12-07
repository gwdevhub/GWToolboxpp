import { useEffect, useState } from 'react';
import { onError } from '../bridge';
import { Button } from './Button';

export function ErrorBar() {
    const [messages, setMessages] = useState<string[]>([]);

    useEffect(
        () =>
            onError((message) =>
                setMessages((current) => (current[current.length - 1] === message ? current : [...current.slice(-2), message])),
            ),
        [],
    );

    if (messages.length === 0) {
        return null;
    }
    return (
        <div role="alert" className="fixed inset-x-0 bottom-0 z-50 flex flex-col gap-1 border-t border-border bg-white p-2">
            {messages.map((message, index) => (
                <div key={`${index}-${message}`} className="flex items-start justify-between gap-2">
                    <span className="error break-words text-sm">{message}</span>
                    <Button onClick={() => setMessages((current) => current.filter((_, position) => position !== index))}>Dismiss</Button>
                </div>
            ))}
        </div>
    );
}
